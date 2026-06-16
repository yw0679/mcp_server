// TCP 版 MCP 服务入口。
// 该文件负责加载插件、构造请求处理器，并启动自定义 Reactor TCP server。
#include <iostream>

#include "local_mcp/core/PluginRegistry.h"
#include "local_mcp/core/ServerRuntime.h"
#include "local_mcp/mcp/McpRequestHandler.h"
#include "local_mcp/transport/TcpReactorServer.h"

int main(int argc, char** argv) {
    local_mcp::ServerOptions options;
    std::string error_message;
    if (!local_mcp::ParseServerOptions(argc, argv, options, error_message)) {
        std::cerr << error_message << "\n";
        return 1;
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

    local_mcp::transport::TcpServerConfig config;
    if (!local_mcp::transport::LoadTcpServerConfigFromEnvironment(
            config,
            error_message)) {
        std::cerr << error_message << "\n";
        return 1;
    }

    local_mcp::mcp::McpRequestHandler handler(registry);
    local_mcp::transport::TcpReactorServer server(handler, config);
    if (!server.Run(error_message)) {
        if (!error_message.empty()) {
            std::cerr << error_message << "\n";
        }
        return 1;
    }

    return 0;
}
