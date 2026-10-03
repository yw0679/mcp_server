// 本地 MCP 测试入口。
// 该文件通过最小断言和 smoke test 覆盖协议层、设备工具、
// 语义检索代理以及 stdio/http 正式链路。
#include <arpa/inet.h>
#include <chrono>
#include <csignal>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include "cpp-httplib/httplib.h"
#include "ToolSemanticSelector.h"
#include "local_mcp/client/McpClient.h"
#include "local_mcp/core/PluginRegistry.h"
#include "local_mcp/core/ServerRuntime.h"
#include "local_mcp/mcp/McpRequestHandler.h"
#include "local_mcp/plugins/device_config/DeviceConfigPlugin.h"
#include "local_mcp/plugins/environment_sensor/EnvironmentSensorPlugin.h"
#include "local_mcp/plugins/device_status/DeviceStatusPlugin.h"

#ifdef LOCAL_MCP_HAS_PROXY
#include "DownstreamMcpClient.h"
#include "ProxyRuntime.h"
#include "SemanticProxyServer.h"
#endif

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace {

struct TestFailure : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

void Require(bool condition, const std::string& message) {
    if (!condition) {
        throw TestFailure(message);
    }
}

void RequireNear(double actual,
                 double expected,
                 double tolerance,
                 const std::string& message) {
    if (std::fabs(actual - expected) > tolerance) {
        std::ostringstream oss;
        oss << message << " expected=" << expected << " actual=" << actual;
        throw TestFailure(oss.str());
    }
}

class EchoPlugin : public local_mcp::ToolPlugin {
public:
    std::vector<local_mcp::ToolDefinition> ListTools() const override {
        return {{
            "echo_status",
            "Return a static status string.",
            {
                {"type", "object"}
            },
            "test",
            {"echo", "status"}
        }};
    }

    bool CallTool(const std::string& name,
                  const json&,
                  local_mcp::ToolCallResult& result) const override {
        if (name != "echo_status") {
            return false;
        }
        result.text = "ok";
        return true;
    }
};

fs::path MakeTempDir(const std::string& name) {
    const fs::path dir =
        fs::temp_directory_path() /
        (name + "_" + std::to_string(::getpid()) + "_" +
         std::to_string(static_cast<long long>(
             std::chrono::steady_clock::now().time_since_epoch().count())));
    fs::create_directories(dir);
    return dir;
}

int AllocatePort() {
    const int sock = ::socket(AF_INET, SOCK_STREAM, 0);
    Require(sock >= 0, "AllocatePort should create socket.");

    sockaddr_in address {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    Require(::bind(sock, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0,
            "AllocatePort should bind socket.");

    socklen_t length = sizeof(address);
    Require(::getsockname(sock, reinterpret_cast<sockaddr*>(&address), &length) == 0,
            "AllocatePort should inspect socket.");
    const int port = ntohs(address.sin_port);
    ::close(sock);
    return port;
}

void TerminateChild(pid_t& child_pid) {
    if (child_pid <= 0) {
        return;
    }
    ::kill(child_pid, SIGTERM);
    ::waitpid(child_pid, nullptr, 0);
    child_pid = -1;
}

std::string ExtractToolText(const json& response) {
    Require(response.contains("result"), "tool response should contain result.");
    Require(response["result"].contains("content"),
            "tool response should contain content.");
    return response["result"]["content"][0]["text"].get<std::string>();
}

bool ExtractToolIsError(const json& response) {
    Require(response.contains("result"), "tool response should contain result.");
    return response["result"].value("isError", false);
}

std::string ToLower(std::string value) {
    for (char& ch : value) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return value;
}

class FakeEmbeddingServer {
public:
    FakeEmbeddingServer() : port_(AllocatePort()) {
        server_.Get("/healthz", [](const httplib::Request&,
                                   httplib::Response& response) {
            response.set_content("{\"status\":\"ok\"}",
                                 "application/json; charset=utf-8");
        });
        server_.Post("/v1/embeddings", [](const httplib::Request& request,
                                          httplib::Response& response) {
            const json body = json::parse(request.body);
            Require(body.contains("input"), "embedding request should contain input.");
            Require(body["input"].is_array(), "embedding input should be an array.");

            json data = json::array();
            for (size_t i = 0; i < body["input"].size(); ++i) {
                const std::string text = body["input"][i].get<std::string>();
                data.push_back({
                    {"index", i},
                    {"embedding", FakeEmbeddingServer::BuildEmbedding(text)}
                });
            }

            response.set_content(
                json({{"data", data}}).dump(),
                "application/json; charset=utf-8");
        });

        thread_ = std::thread([this]() {
            server_.listen("127.0.0.1", port_);
        });

        httplib::Client client("127.0.0.1", port_);
        client.set_connection_timeout(0, 200000);
        client.set_read_timeout(1, 0);
        client.set_write_timeout(1, 0);
        bool healthy = false;
        for (int attempt = 0; attempt < 30; ++attempt) {
            if (auto response = client.Get("/healthz")) {
                if (response->status == 200) {
                    healthy = true;
                    break;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        Require(healthy, "fake embedding server should become healthy.");
    }

    ~FakeEmbeddingServer() {
        server_.stop();
        if (thread_.joinable()) {
            thread_.join();
        }
    }

    std::string base_url() const {
        return "http://127.0.0.1:" + std::to_string(port_);
    }

private:
    static json BuildEmbedding(const std::string& text) {
        const std::string lower = ToLower(text);
        double status_score = 0.1;
        double config_score = 0.1;
        if (lower.find("cpu") != std::string::npos ||
            lower.find("memory") != std::string::npos ||
            lower.find("network") != std::string::npos ||
            lower.find("status") != std::string::npos ||
            lower.find("board") != std::string::npos ||
            lower.find("version") != std::string::npos ||
            lower.find("板子") != std::string::npos ||
            lower.find("状态") != std::string::npos) {
            status_score = 1.0;
        }
        if (lower.find("config") != std::string::npos ||
            lower.find("apply") != std::string::npos ||
            lower.find("write") != std::string::npos ||
            lower.find("修改") != std::string::npos ||
            lower.find("配置") != std::string::npos) {
            config_score = 1.0;
        }
        if (lower.find("file") != std::string::npos ||
            lower.find("log") != std::string::npos ||
            lower.find("日志") != std::string::npos) {
            status_score += 0.2;
            config_score += 0.2;
        }
        return json::array({status_score, config_score});
    }

    httplib::Server server_;
    std::thread thread_;
    int port_;
};

void TestServerOptions() {
    local_mcp::ServerOptions options;
    std::string error_message;
    std::vector<std::string> values = {
        "server",
        "--config=/tmp/device.json",
        "--plugins-dir=/tmp/plugins",
        "--log-level=debug",
        "--add-test-tools=on"
    };
    std::vector<char*> argv;
    for (auto& value : values) {
        argv.push_back(value.data());
    }
    const bool ok = local_mcp::ParseServerOptions(
        static_cast<int>(argv.size()),
        argv.data(),
        options,
        error_message);
    Require(ok, "ParseServerOptions should accept valid arguments.");
    Require(options.config_path == "/tmp/device.json", "config path should be parsed.");
    Require(options.plugins_dir == "/tmp/plugins", "plugins dir should be parsed.");
    Require(options.log_level == "debug", "log level should be parsed.");
    Require(options.add_test_tools, "add_test_tools should be parsed.");
}

void TestMcpRequestHandler() {
    local_mcp::PluginRegistry registry;
    std::string error_message;
    Require(registry.RegisterPlugin(std::make_unique<EchoPlugin>(), error_message),
            "echo plugin should register.");

    local_mcp::mcp::McpRequestHandler handler(registry);
    const auto initialize = handler.HandleJson(json{
        {"jsonrpc", "2.0"},
        {"id", 1},
        {"method", "initialize"}
    });
    Require(initialize.has_response, "initialize should return response.");
    Require(initialize.response["result"]["capabilities"].contains("tools"),
            "initialize should expose tools capability.");

    const auto list = handler.HandleJson(json{
        {"jsonrpc", "2.0"},
        {"id", 2},
        {"method", "tools/list"}
    });
    Require(list.response["result"]["tools"].is_array(), "tools/list should return tool array.");
    Require(list.response["result"]["tools"][0]["category"] == "test",
            "tools/list should include tool category.");

    const auto call = handler.HandleJson(json{
        {"jsonrpc", "2.0"},
        {"id", 3},
        {"method", "tools/call"},
        {"params", {{"name", "echo_status"}, {"arguments", json::object()}}}
    });
    Require(call.response["result"]["content"][0]["text"] == "ok",
            "tools/call should dispatch to plugin.");
}

void TestDeviceConfigPlugin() {
    const fs::path temp_dir = MakeTempDir("local_mcp_config");
    const fs::path config_path = temp_dir / "device.json";
    ::setenv("LOCAL_MCP_DEVICE_CONFIG_PATH", config_path.c_str(), 1);

    local_mcp::plugins::device_config::DeviceConfigPlugin plugin;
    local_mcp::ToolCallResult result;
    Require(plugin.CallTool("get_device_config", json::object(), result),
            "get_device_config should execute.");
    json payload = json::parse(result.text);
    Require(payload["exists"] == false, "missing config should be reported as absent.");

    Require(plugin.CallTool(
                "validate_device_config",
                json{{"config", {{"report_interval_sec", -1}}}},
                result),
            "validate_device_config should execute.");
    payload = json::parse(result.text);
    Require(payload["valid"] == false, "negative report interval should fail validation.");

    const json valid_config = {
        {"device_id", "board-01"},
        {"report_interval_sec", 30},
        {"log_level", "info"},
        {"network", {{"hostname", "board-01"}, {"port", 8080}}},
        {"features", {{"telemetry", true}}}
    };
    Require(plugin.CallTool(
                "apply_device_config",
                json{{"config", valid_config}},
                result),
            "apply_device_config should execute.");
    payload = json::parse(result.text);
    Require(payload["applied"] == true, "valid config should be applied.");
    Require(fs::exists(config_path), "config file should be written to disk.");
}

void TestDeviceStatusPlugin() {
    local_mcp::plugins::device_status::DeviceStatusPlugin plugin;
    local_mcp::ToolCallResult result;
    Require(plugin.CallTool(
                "get_device_status",
                json{{"sections", json::array({"memory", "version"})}},
                result),
            "get_device_status should execute.");
    const json payload = json::parse(result.text);
    Require(payload.contains("memory"), "status payload should include memory section.");
    Require(payload.contains("version"), "status payload should include version section.");
}

void TestEnvironmentSensorPlugin() {
    ::setenv("LOCAL_MCP_SHT3X_MOCK_DATA_HEX", "6666938000a2", 1);
    ::unsetenv("LOCAL_MCP_SHT3X_MOCK_ERROR");

    local_mcp::plugins::environment_sensor::EnvironmentSensorPlugin plugin;
    local_mcp::ToolCallResult result;
    Require(plugin.CallTool(
                "get_environment_status",
                json::object(),
                result),
            "get_environment_status should execute.");
    Require(!result.is_error, "mock environment status should succeed.");
    json payload = json::parse(result.text);
    Require(payload["sensor"]["address"] == "0x44",
            "mock environment status should auto-detect default address.");
    Require(payload["sensor"]["bus_device"] == "/dev/i2c-3",
            "mock environment status should use the Orange Pi I2C3 default bus.");
    RequireNear(payload["measurement"]["temperature_c"].get<double>(),
                25.0,
                0.01,
                "temperature should be converted from mock frame.");
    RequireNear(payload["measurement"]["humidity_pct"].get<double>(),
                50.0,
                0.01,
                "humidity should be converted from mock frame.");

    Require(plugin.CallTool(
                "get_environment_alert",
                json{
                    {"thresholds", {
                        {"temperature_max_c", 24.0},
                        {"humidity_max_pct", 40.0}
                    }}
                },
                result),
            "get_environment_alert should execute.");
    Require(!result.is_error, "mock environment alert should succeed.");
    payload = json::parse(result.text);
    Require(payload["overall_status"] == "alert",
            "threshold breach should trigger alert status.");
    Require(payload["alerts"].size() == 2,
            "temperature and humidity should both raise alerts.");

    ::setenv("LOCAL_MCP_SHT3X_MOCK_DATA_HEX", "6666938000ff", 1);
    Require(plugin.CallTool(
                "get_environment_status",
                json::object(),
                result),
            "get_environment_status should still return a tool result on CRC failure.");
    Require(result.is_error, "CRC mismatch should be surfaced as tool error.");
    payload = json::parse(result.text);
    Require(payload["error"]["code"] == "CRC_MISMATCH",
            "CRC mismatch should return explicit error code.");

    ::unsetenv("LOCAL_MCP_SHT3X_MOCK_DATA_HEX");
    ::setenv("LOCAL_MCP_SHT3X_MOCK_ERROR", "I2C_DEVICE_NOT_FOUND", 1);
    Require(plugin.CallTool(
                "get_environment_status",
                json::object(),
                result),
            "get_environment_status should return mocked device-open failure.");
    Require(result.is_error, "missing I2C device should be reported as error.");
    payload = json::parse(result.text);
    Require(payload["error"]["code"] == "I2C_DEVICE_NOT_FOUND",
            "I2C open failure should return explicit error code.");

    ::unsetenv("LOCAL_MCP_SHT3X_MOCK_ERROR");
    ::unsetenv("LOCAL_MCP_SHT3X_MOCK_DATA_HEX");
}

void TestSemanticSelectorRequiresEmbeddingConfig() {
#ifdef LOCAL_MCP_HAS_SEMANTIC
    local_mcp::retrieval::ToolSemanticSelector selector({});
    selector.ResetTools({
        {"get_device_status",
         "读取板子 CPU、内存、网络和进程状态。",
         json::object(),
         "device_status",
         {"board", "cpu", "memory", "network"}},
        {"apply_device_config",
         "写入新的设备配置并应用。",
         json::object(),
         "device_config",
         {"config", "apply", "device"}},
        {"read_file",
         "读取配置和诊断日志文件。",
         json::object(),
         "filesystem",
         {"config", "log", "read"}}
    });

    std::vector<local_mcp::ToolDefinition> selected_tools;
    std::string error_message;
    Require(!selector.SelectTools("查看板子 CPU 和内存状态", 2, selected_tools, error_message),
            "semantic selector should fail without embedding config.");
    Require(error_message.find("embedding_model") != std::string::npos ||
                error_message.find("base_url") != std::string::npos,
            "semantic selector should explain missing embedding config.");
#endif
}

#ifdef LOCAL_MCP_HAS_PROXY
class FakeDownstreamClient : public local_mcp::proxy::DownstreamMcpClient {
public:
    void SetTools(std::vector<local_mcp::ToolDefinition> tools) {
        tools_ = std::move(tools);
    }

    void SetToolResult(const std::string& name,
                       std::string text,
                       bool is_error = false) {
        tool_results_[name] = {is_error, std::move(text)};
    }

    void SetListFailure(std::string error_message) {
        list_ok_ = false;
        list_error_ = std::move(error_message);
    }

    bool Initialize(std::string& error_message) override {
        if (!initialize_ok_) {
            error_message = "initialize failed";
            return false;
        }
        return true;
    }

    bool ListTools(std::vector<local_mcp::ToolDefinition>& tools,
                   std::string& error_message) override {
        if (!list_ok_) {
            error_message = list_error_;
            return false;
        }
        tools = tools_;
        return true;
    }

    bool CallTool(const std::string& name,
                  const json&,
                  local_mcp::ToolCallResult& result,
                  std::string& error_message) override {
        const auto it = tool_results_.find(name);
        if (it == tool_results_.end()) {
            error_message = "unknown fake tool";
            return false;
        }
        result = it->second;
        return true;
    }

private:
    bool initialize_ok_ = true;
    bool list_ok_ = true;
    std::string list_error_ = "list failed";
    std::vector<local_mcp::ToolDefinition> tools_;
    std::map<std::string, local_mcp::ToolCallResult> tool_results_;
};

void TestSemanticProxyServer() {
    FakeEmbeddingServer embedding_server;
    auto fake_client = std::make_unique<FakeDownstreamClient>();
    auto* fake_client_ptr = fake_client.get();
    fake_client_ptr->SetTools({
        {"get_device_status",
         "读取板子 CPU、内存、网络和进程状态。",
         json::object(),
         "device_status",
         {"board", "cpu", "memory", "network"}},
        {"apply_device_config",
         "写入新的设备配置并应用。",
         json::object(),
         "device_config",
         {"config", "apply", "device"}},
        {"read_file",
         "读取配置和诊断日志文件。",
         json::object(),
         "filesystem",
         {"config", "log", "read"}}
    });
    fake_client_ptr->SetToolResult("get_device_status", "{\"status\":\"ok\"}");
    fake_client_ptr->SetToolResult("apply_device_config", "{\"applied\":true}");
    fake_client_ptr->SetToolResult("read_file", "{\"path\":\"/tmp/log.txt\"}");

    local_mcp::proxy::SemanticProxyServer server(
        std::move(fake_client),
        {
            {embedding_server.base_url(), "", "fake-embedding", ""},
            2
        });

    std::string error_message;
    Require(server.Start(error_message), "semantic proxy should start.");

    const auto initialize = server.HandleJson(json{
        {"jsonrpc", "2.0"},
        {"id", 1},
        {"method", "initialize"}
    });
    Require(initialize.response["result"]["capabilities"].contains("tools"),
            "proxy initialize should expose tools capability.");

    const auto tools = server.HandleJson(json{
        {"jsonrpc", "2.0"},
        {"id", 2},
        {"method", "tools/list"}
    });
    Require(tools.response["result"]["tools"].size() == 3,
            "proxy tools/list should only expose three proxy tools.");

    const auto discover = server.HandleJson(json{
        {"jsonrpc", "2.0"},
        {"id", 3},
        {"method", "tools/call"},
        {"params", {
            {"name", "discover_tools"},
            {"arguments", {
                {"query", "查看板子 CPU 和内存状态"},
                {"top_k", 2}
            }}
        }}
    });
    Require(!ExtractToolIsError(discover.response),
            "discover_tools should succeed with embedding config.");
    const json discover_payload = json::parse(ExtractToolText(discover.response));
    Require(discover_payload["tools"][0]["name"] == "get_device_status",
            "discover_tools should rank device status tool first.");

    const auto execute = server.HandleJson(json{
        {"jsonrpc", "2.0"},
        {"id", 4},
        {"method", "tools/call"},
        {"params", {
            {"name", "execute_tool"},
            {"arguments", {
                {"name", "get_device_status"},
                {"arguments", json::object()}
            }}
        }}
    });
    Require(ExtractToolText(execute.response) == "{\"status\":\"ok\"}",
            "execute_tool should forward downstream tool result.");

    fake_client_ptr->SetListFailure("downstream temporarily unavailable");
    const auto refresh = server.HandleJson(json{
        {"jsonrpc", "2.0"},
        {"id", 5},
        {"method", "tools/call"},
        {"params", {
            {"name", "refresh_tool_index"},
            {"arguments", json::object()}
        }}
    });
    Require(ExtractToolIsError(refresh.response),
            "refresh_tool_index should report downstream failure.");
    Require(ExtractToolText(refresh.response).find("temporarily unavailable") !=
                std::string::npos,
            "refresh failure should surface downstream reason.");

    const auto execute_after_failed_refresh = server.HandleJson(json{
        {"jsonrpc", "2.0"},
        {"id", 6},
        {"method", "tools/call"},
        {"params", {
            {"name", "execute_tool"},
            {"arguments", {
                {"name", "get_device_status"},
                {"arguments", json::object()}
            }}
        }}
    });
    Require(!ExtractToolIsError(execute_after_failed_refresh.response),
            "failed refresh should not break the last usable tool index.");
}

void TestProxyEnvFileCompatibility() {
    const fs::path temp_dir = MakeTempDir("local_mcp_proxy_env");
    const fs::path env_path = temp_dir / ".env.local";

    {
        std::ofstream output(env_path);
        Require(output.is_open(), "proxy env test should create .env.local.");
        output << "LOCAL_MCP_LLM_BASE_URL=http://127.0.0.1:9000/v1\n";
        output << "LOCAL_MCP_LLM_API_KEY=test-api-key\n";
        output << "LOCAL_MCP_LLM_EMBEDDING_MODEL=test-embedding-model\n";
    }

    const fs::path previous_cwd = fs::current_path();
    fs::current_path(temp_dir);

    try {
        local_mcp::proxy::ProxyServerOptions options;
        std::string error_message;
        std::vector<std::string> values = {
            "semantic_proxy_stdio",
            "--downstream-transport=stdio",
            "--downstream-stdio-path=/tmp/local_mcp_server_stdio"
        };
        std::vector<char*> argv;
        for (auto& value : values) {
            argv.push_back(value.data());
        }

        const bool ok = local_mcp::proxy::ParseProxyServerOptions(
            static_cast<int>(argv.size()),
            argv.data(),
            options,
            error_message);
        Require(ok, "proxy options should load legacy embedding config from .env.local.");
        Require(options.embedding_base_url == "http://127.0.0.1:9000/v1",
                "proxy should map legacy base URL from .env.local.");
        Require(options.embedding_api_key == "test-api-key",
                "proxy should map legacy API key from .env.local.");
        Require(options.embedding_model == "test-embedding-model",
                "proxy should map legacy embedding model from .env.local.");
    } catch (...) {
        fs::current_path(previous_cwd);
        throw;
    }

    fs::current_path(previous_cwd);
}
#endif

void TestStdioSmoke() {
#ifdef LOCAL_MCP_TEST_STDIO_SERVER_PATH
    const fs::path temp_dir = MakeTempDir("local_mcp_stdio_smoke");
    const fs::path config_path = temp_dir / "device.json";
    local_mcp::StdioMcpClient client(
        LOCAL_MCP_TEST_STDIO_SERVER_PATH,
        {
            "--config=" + config_path.string(),
            "--add-test-tools=off"
        });
    std::string error_message;
    Require(client.Initialize(error_message), "stdio smoke initialize should succeed.");

    std::vector<local_mcp::ToolDefinition> tools;
    Require(client.ListTools(tools, error_message), "stdio smoke tools/list should succeed.");
    bool saw_status_tool = false;
    bool saw_environment_tool = false;
    for (const auto& tool : tools) {
        if (tool.name == "get_device_status") {
            saw_status_tool = true;
        }
        if (tool.name == "get_environment_status") {
            saw_environment_tool = true;
        }
    }
    Require(saw_status_tool, "stdio smoke should expose device status tool.");
    Require(saw_environment_tool, "stdio smoke should expose environment sensor tool.");
#endif
}

void TestHttpSmoke() {
#ifdef LOCAL_MCP_TEST_HTTP_SERVER_PATH
    const fs::path temp_dir = MakeTempDir("local_mcp_http_smoke");
    const fs::path config_path = temp_dir / "device.json";
    const int port = AllocatePort();
    const std::string config_argument = "--config=" + config_path.string();
    pid_t child_pid = ::fork();
    Require(child_pid >= 0, "fork should succeed for HTTP smoke test.");
    if (child_pid == 0) {
        const std::string port_text = std::to_string(port);
        ::setenv("MCP_HTTP_HOST", "127.0.0.1", 1);
        ::setenv("MCP_HTTP_PORT", port_text.c_str(), 1);
        std::vector<char*> argv = {
            const_cast<char*>(LOCAL_MCP_TEST_HTTP_SERVER_PATH),
            const_cast<char*>(config_argument.c_str()),
            const_cast<char*>("--add-test-tools=off"),
            nullptr
        };
        ::execv(LOCAL_MCP_TEST_HTTP_SERVER_PATH, argv.data());
        _exit(127);
    }

    httplib::Client client("127.0.0.1", port);
    client.set_connection_timeout(0, 200000);
    client.set_read_timeout(2, 0);
    client.set_write_timeout(2, 0);

    bool healthy = false;
    for (int attempt = 0; attempt < 30; ++attempt) {
        if (auto response = client.Get("/healthz")) {
            if (response->status == 200) {
                healthy = true;
                break;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    try {
        Require(healthy, "HTTP smoke server should become healthy.");
        const auto initialize = client.Post(
            "/mcp",
            json({
                {"jsonrpc", "2.0"},
                {"id", 1},
                {"method", "initialize"}
            }).dump(),
            "application/json; charset=utf-8");
        Require(static_cast<bool>(initialize), "HTTP initialize request should succeed.");
        const json payload = json::parse(initialize->body);
        Require(payload.contains("result"), "HTTP initialize should return result.");
    } catch (...) {
        TerminateChild(child_pid);
        throw;
    }
    TerminateChild(child_pid);
#endif
}

#ifdef LOCAL_MCP_HAS_PROXY
void TestProxyStdioSmoke() {
#ifdef LOCAL_MCP_TEST_PROXY_STDIO_PATH
#ifdef LOCAL_MCP_TEST_STDIO_SERVER_PATH
    FakeEmbeddingServer embedding_server;
    local_mcp::StdioMcpClient client(
        LOCAL_MCP_TEST_PROXY_STDIO_PATH,
        {
            "--downstream-transport=stdio",
            "--downstream-stdio-path=" LOCAL_MCP_TEST_STDIO_SERVER_PATH,
            "--embedding-base-url=" + embedding_server.base_url(),
            "--embedding-model=fake-embedding",
            "--top-k-default=3"
        });
    std::string error_message;
    Require(client.Initialize(error_message), "proxy stdio initialize should succeed.");

    std::vector<local_mcp::ToolDefinition> tools;
    Require(client.ListTools(tools, error_message), "proxy stdio tools/list should succeed.");
    Require(tools.size() == 3, "proxy stdio should only expose three tools.");

    local_mcp::ToolCallResult result;
    Require(client.CallTool(
                "discover_tools",
                json{{"query", "查看板子 CPU 和内存状态"}, {"top_k", 2}},
                result,
                error_message),
            "proxy stdio discover_tools should succeed.");
    const json discover_payload = json::parse(result.text);
    Require(discover_payload["tools"][0]["name"] == "get_device_status",
            "proxy stdio discover_tools should rank status tool first.");

    Require(client.CallTool(
                "execute_tool",
                json{
                    {"name", "get_device_status"},
                    {"arguments", {
                        {"sections", json::array({"version"})}
                    }}
                },
                result,
                error_message),
            "proxy stdio execute_tool should succeed.");
    const json execute_payload = json::parse(result.text);
    Require(execute_payload.contains("version"),
            "proxy stdio execute_tool should reach downstream status tool.");
#endif
#endif
}

void TestProxyHttpDownstreamSmoke() {
#ifdef LOCAL_MCP_TEST_PROXY_STDIO_PATH
#ifdef LOCAL_MCP_TEST_HTTP_SERVER_PATH
    const fs::path temp_dir = MakeTempDir("local_mcp_proxy_http_smoke");
    const fs::path config_path = temp_dir / "device.json";
    const int port = AllocatePort();
    const std::string config_argument = "--config=" + config_path.string();
    pid_t child_pid = ::fork();
    Require(child_pid >= 0, "fork should succeed for proxy HTTP smoke test.");
    if (child_pid == 0) {
        const std::string port_text = std::to_string(port);
        ::setenv("MCP_HTTP_HOST", "127.0.0.1", 1);
        ::setenv("MCP_HTTP_PORT", port_text.c_str(), 1);
        std::vector<char*> argv = {
            const_cast<char*>(LOCAL_MCP_TEST_HTTP_SERVER_PATH),
            const_cast<char*>(config_argument.c_str()),
            const_cast<char*>("--add-test-tools=off"),
            nullptr
        };
        ::execv(LOCAL_MCP_TEST_HTTP_SERVER_PATH, argv.data());
        _exit(127);
    }

    httplib::Client health_client("127.0.0.1", port);
    health_client.set_connection_timeout(0, 200000);
    health_client.set_read_timeout(2, 0);
    health_client.set_write_timeout(2, 0);

    bool healthy = false;
    for (int attempt = 0; attempt < 30; ++attempt) {
        if (auto response = health_client.Get("/healthz")) {
            if (response->status == 200) {
                healthy = true;
                break;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    try {
        Require(healthy, "proxy HTTP downstream smoke should have a healthy server.");
        FakeEmbeddingServer embedding_server;
        local_mcp::StdioMcpClient client(
            LOCAL_MCP_TEST_PROXY_STDIO_PATH,
            {
                "--downstream-transport=http",
                "--downstream-http-url=http://127.0.0.1:" + std::to_string(port) + "/mcp",
                "--embedding-base-url=" + embedding_server.base_url(),
                "--embedding-model=fake-embedding",
                "--top-k-default=3"
            });

        std::string error_message;
        Require(client.Initialize(error_message),
                "proxy with HTTP downstream should initialize.");

        local_mcp::ToolCallResult result;
        Require(client.CallTool(
                    "execute_tool",
                    json{
                        {"name", "get_device_status"},
                        {"arguments", {
                            {"sections", json::array({"version"})}
                        }}
                    },
                    result,
                    error_message),
                "proxy with HTTP downstream should execute tools.");
        const json payload = json::parse(result.text);
        Require(payload.contains("version"),
                "proxy HTTP downstream should return status payload.");
    } catch (...) {
        TerminateChild(child_pid);
        throw;
    }

    TerminateChild(child_pid);
#endif
#endif
}
#endif

}  // namespace

int main() {
    try {
        TestServerOptions();
        TestMcpRequestHandler();
        TestDeviceConfigPlugin();
        TestDeviceStatusPlugin();
        TestEnvironmentSensorPlugin();
        TestSemanticSelectorRequiresEmbeddingConfig();
#ifdef LOCAL_MCP_HAS_PROXY
        TestProxyEnvFileCompatibility();
        TestSemanticProxyServer();
#endif
        TestStdioSmoke();
        TestHttpSmoke();
#ifdef LOCAL_MCP_HAS_PROXY
        TestProxyStdioSmoke();
        TestProxyHttpDownstreamSmoke();
#endif
        std::cout << "All local_mcp tests passed.\n";
        return 0;
    } catch (const TestFailure& failure) {
        std::cerr << "Test failed: " << failure.what() << "\n";
        return 1;
    } catch (const std::exception& exception) {
        std::cerr << "Unexpected error: " << exception.what() << "\n";
        return 1;
    }
}
