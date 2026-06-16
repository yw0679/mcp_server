// HTTP MCP client 实现。
// 该文件负责拉起本地 HTTP MCP 服务子进程、等待服务就绪，
// 再通过 POST /mcp 完成 initialize、tools/list 和 tools/call 请求。
#include "local_mcp/client/McpClient.h"

#include <utility>

#include "cpp-httplib/httplib.h"

#include "McpClientInternal.h"

using json = nlohmann::json;

namespace local_mcp {
namespace {

// 解析单次 SSE message 事件，提取 data 行里的 JSON 字符串。
bool ParseSingleSseMessage(const std::string& body,
                           std::string& json_payload,
                           std::string& error_message) {
    json_payload.clear();
    std::string event_name;
    bool saw_event = false;

    size_t start = 0;
    while (start <= body.size()) {
        size_t end = body.find('\n', start);
        std::string line = end == std::string::npos
            ? body.substr(start)
            : body.substr(start, end - start);
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }

        if (line.empty()) {
            if (!json_payload.empty()) {
                saw_event = true;
                break;
            }
        } else if (line.rfind("event:", 0) == 0) {
            event_name = line.substr(std::string("event:").size());
            if (!event_name.empty() && event_name.front() == ' ') {
                event_name.erase(0, 1);
            }
        } else if (line.rfind("data:", 0) == 0) {
            std::string fragment = line.substr(std::string("data:").size());
            if (!fragment.empty() && fragment.front() == ' ') {
                fragment.erase(0, 1);
            }
            if (!json_payload.empty()) {
                json_payload += "\n";
            }
            json_payload += fragment;
        }

        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }

    if (!saw_event && !json_payload.empty()) {
        saw_event = true;
    }
    if (!saw_event) {
        error_message = "HTTP MCP response was not a valid SSE event.";
        return false;
    }
    if (event_name != "message") {
        error_message = "HTTP MCP SSE event type was not 'message'.";
        return false;
    }
    return true;
}

}  // namespace

// 保存 HTTP server 可执行文件路径，后续需要时再按需拉起子进程。
HttpMcpClient::HttpMcpClient(std::string server_executable,
                             std::vector<std::string> server_arguments)
    : server_executable_(std::move(server_executable)),
      server_arguments_(std::move(server_arguments)) {}

// 析构时关闭后台 HTTP server 子进程，避免遗留孤儿进程。
HttpMcpClient::~HttpMcpClient() {
    Shutdown();
}

// 启动服务并发送 initialize 请求，建立 MCP 会话。
bool HttpMcpClient::Initialize(std::string& error_message) {
    if (!EnsureStarted(error_message)) {
        return false;
    }

    json response;
    return SendRequest(
               {
                   {"jsonrpc", "2.0"},
                   {"id", next_request_id_++},
                   {"method", "initialize"}
               },
               response,
               error_message) &&
           !detail::ParseJsonRpcError(response, error_message);
}

// 请求服务端返回当前可用的工具定义列表。
bool HttpMcpClient::ListTools(std::vector<ToolDefinition>& tools,
                              std::string& error_message) {
    json response;
    if (!SendRequest(
            {
                {"jsonrpc", "2.0"},
                {"id", next_request_id_++},
                {"method", "tools/list"}
            },
            response,
            error_message)) {
        return false;
    }
    return detail::ParseToolDefinitions(response, tools, error_message);
}

// 通过 tools/call 请求执行指定工具，并解析返回内容。
bool HttpMcpClient::CallTool(const std::string& name,
                             const json& arguments,
                             ToolCallResult& result,
                             std::string& error_message) {
    json response;
    if (!SendRequest(
            {
                {"jsonrpc", "2.0"},
                {"id", next_request_id_++},
                {"method", "tools/call"},
                {"params", {
                    {"name", name},
                    {"arguments", arguments}
                }}
            },
            response,
            error_message)) {
        return false;
    }
    return detail::ParseToolResultObject(response, result, error_message);
}

// 确保本地 HTTP MCP server 已启动并且健康检查可达。
bool HttpMcpClient::EnsureStarted(std::string& error_message) {
    if (child_pid_ > 0) {
        return true;
    }

    port_ = detail::AllocatePort(error_message);
    if (port_ == 0) {
        return false;
    }

    child_pid_ = ::fork();
    if (child_pid_ < 0) {
        error_message = std::string("fork failed: ") + std::strerror(errno);
        return false;
    }

    if (child_pid_ == 0) {
        const std::string port_text = std::to_string(port_);
        detail::SilenceChildStderr();
        ::setenv("MCP_HTTP_HOST", host_.c_str(), 1);
        ::setenv("MCP_HTTP_PORT", port_text.c_str(), 1);

        std::vector<char*> argv;
        argv.reserve(server_arguments_.size() + 2U);
        argv.push_back(const_cast<char*>(server_executable_.c_str()));
        for (auto& argument : server_arguments_) {
            argv.push_back(const_cast<char*>(argument.c_str()));
        }
        argv.push_back(nullptr);
        ::execv(server_executable_.c_str(), argv.data());
        _exit(127);
    }

    httplib::Client client(host_, port_);
    client.set_connection_timeout(0, 200000);
    client.set_read_timeout(0, 500000);
    client.set_write_timeout(0, 500000);

    for (int attempt = 0; attempt < detail::kStartupAttempts; ++attempt) {
        if (!detail::WaitForChildReady(child_pid_, error_message)) {
            detail::TerminateChild(child_pid_);
            return false;
        }

        if (auto response = client.Get("/")) {
            if (response->status == 200) {
                return true;
            }
        }
        std::this_thread::sleep_for(detail::kStartupPause);
    }

    error_message = "Timed out waiting for HTTP MCP server to start.";
    detail::TerminateChild(child_pid_);
    return false;
}

// 通过 HTTP POST 发送单个 JSON-RPC 请求，并解析返回的 JSON。
bool HttpMcpClient::SendRequest(const json& request,
                                json& response,
                                std::string& error_message) {
    if (!EnsureStarted(error_message)) {
        return false;
    }

    httplib::Client client(host_, port_);
    client.set_connection_timeout(0, 500000);
    client.set_read_timeout(120, 0);
    client.set_write_timeout(120, 0);

    httplib::Headers headers = {
        {"Accept", "text/event-stream"}
    };
    const auto http_response = client.Post(
        "/mcp",
        headers,
        request.dump(),
        "application/json; charset=utf-8");
    if (!http_response) {
        error_message = "HTTP MCP request failed.";
        return false;
    }

    std::string response_body = http_response->body;
    if (http_response->get_header_value("Content-Type").find("text/event-stream") !=
        std::string::npos) {
        if (!ParseSingleSseMessage(http_response->body, response_body, error_message)) {
            return false;
        }
    }

    try {
        response = json::parse(response_body);
        return true;
    } catch (const json::exception& e) {
        error_message = std::string("Invalid JSON returned by HTTP MCP server: ") + e.what();
        return false;
    }
}

// 停止后台 HTTP server 子进程并清理进程状态。
void HttpMcpClient::Shutdown() {
    detail::TerminateChild(child_pid_);
}

}  // namespace local_mcp
