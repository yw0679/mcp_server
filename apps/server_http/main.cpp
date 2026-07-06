// HTTP 版 MCP 服务入口。
// 该文件负责注册文件系统插件、启动 cpp-httplib 服务器，
// 对外暴露 GET / 与 POST /mcp，并把协议响应包装成单次 SSE 事件。
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string>

#include "cpp-httplib/httplib.h"

#include "local_mcp/core/ServerRuntime.h"
#include "local_mcp/core/PluginRegistry.h"
#include "local_mcp/mcp/McpRequestHandler.h"

namespace {

constexpr char kDefaultHttpHost[] = "0.0.0.0";
constexpr int kDefaultHttpPort = 3000;

// 把单次 JSON-RPC 响应包装成一个 SSE message 事件。
std::string BuildSseBody(const std::string& json_payload) {
    return "event: message\ndata: " + json_payload + "\n\n";
}

// 读取 HTTP 监听地址，未配置时退回默认 host。
std::string GetHttpHost() {
    const char* env = std::getenv("MCP_HTTP_HOST");
    if (env == nullptr || *env == '\0') {
        return kDefaultHttpHost;
    }
    return env;
}

// 读取并校验 HTTP 监听端口，不合法时回退到默认端口。
int GetHttpPort() {
    const char* env = std::getenv("MCP_HTTP_PORT");
    if (env == nullptr || *env == '\0') {
        return kDefaultHttpPort;
    }

    char* end = nullptr;
    const long value = std::strtol(env, &end, 10);
    if (end == env || *end != '\0' || value <= 0 ||
        value > std::numeric_limits<unsigned short>::max()) {
        std::cerr << "Invalid MCP_HTTP_PORT '" << env
                  << "', fallback to " << kDefaultHttpPort << "\n";
        return kDefaultHttpPort;
    }

    return static_cast<int>(value);
}

// 返回 405 响应，提示客户端使用 POST /mcp 调用协议接口。
void SetMethodNotAllowed(httplib::Response& response,
                         const std::string& message) {
    response.status = 405;
    response.set_header("Allow", "POST");
    response.set_content(
        "{\"error\":\"" + message + "\"}",
        "application/json; charset=utf-8");
}

}  // namespace

// 启动 HTTP 版 MCP 服务并注册基础探活与协议路由。
int main(int argc, char** argv) {
    local_mcp::ServerOptions options;
    std::string error_message;
    if (!local_mcp::ParseServerOptions(argc, argv, options, error_message)) {
        std::cerr << error_message << "\n";
        return 1;
    }

    if (options.print_version) {
        std::cout << local_mcp::GetServerVersionString() << "\n";
        return 0;
    }

    local_mcp::ApplyRuntimeEnvironment(options);

    local_mcp::PluginRegistry registry;
    if (!local_mcp::RegisterPlugins(registry, options, error_message)) {
        std::cerr << error_message << "\n";
        return 1;
    }

    if (options.dump_tools_json) {
        std::cout << local_mcp::BuildToolInventoryJson(registry).dump() << "\n";
        return 0;
    }

    const std::string http_host = GetHttpHost();
    const int http_port = GetHttpPort();

    local_mcp::mcp::McpRequestHandler handler(registry);
    httplib::Server server;

    server.Get("/", [](const httplib::Request&, httplib::Response& response) {
        response.set_content(
            "local_mcp HTTP server is running.\nUse POST /mcp for JSON-RPC requests.\n",
            "text/plain; charset=utf-8");
    });

    server.Get("/healthz", [](const httplib::Request&, httplib::Response& response) {
        response.set_content("{\"status\":\"ok\"}", "application/json; charset=utf-8");
    });

    server.Get("/mcp", [](const httplib::Request&, httplib::Response& response) {
        SetMethodNotAllowed(response, "Use POST /mcp for MCP requests");
    });

    server.Post("/mcp", [&](const httplib::Request& request,
                            httplib::Response& response) {
        const auto result = handler.HandleText(request.body);
        if (!result.has_response) {
            response.status = 202;
            response.set_content("", "application/json; charset=utf-8");
            return;
        }

        const std::string payload = result.response.dump();
        response.status = 200;
        response.set_header("Cache-Control", "no-cache");
        const std::string accept = request.get_header_value("Accept");
        if (accept.find("text/event-stream") != std::string::npos) {
            response.set_content(
                BuildSseBody(payload),
                "text/event-stream; charset=utf-8");
        } else {
            response.set_content(
                payload,
                "application/json; charset=utf-8");
        }
    });

    std::cerr << "local_mcp HTTP server listening on http://"
              << http_host << ":" << http_port << "/mcp\n";

    if (!server.listen(http_host.c_str(), http_port)) {
        std::cerr << "Failed to start HTTP server on "
                  << http_host << ":" << http_port << "\n";
        return 1;
    }

    return 0;
}
