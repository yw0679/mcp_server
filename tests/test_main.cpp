// 本地 MCP 测试入口。
// 该文件通过最小断言和子进程 smoke test 覆盖协议层、设备插件、
// 语义检索回退逻辑以及 stdio/http 两条正式传输链路。
#include <arpa/inet.h>
#include <chrono>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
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
#include "local_mcp/plugins/device_status/DeviceStatusPlugin.h"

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

void TestSemanticSelectorRequiresEmbeddingConfig() {
#if LOCAL_MCP_HAS_SEMANTIC
    local_mcp::agent::ToolSemanticSelector selector({});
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
    for (const auto& tool : tools) {
        if (tool.name == "get_device_status") {
            saw_status_tool = true;
            break;
        }
    }
    Require(saw_status_tool, "stdio smoke should expose device status tool.");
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

}  // namespace

int main() {
    try {
        TestServerOptions();
        TestMcpRequestHandler();
        TestDeviceConfigPlugin();
        TestDeviceStatusPlugin();
        TestSemanticSelectorRequiresEmbeddingConfig();
        TestStdioSmoke();
        TestHttpSmoke();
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
