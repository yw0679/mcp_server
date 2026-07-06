// stdio 版 MCP 服务入口。
// 该文件负责注册文件系统插件、创建请求处理器，
// 并持续从 stdin 读取 JSON-RPC 文本请求，再把响应写回 stdout。
#include <iostream>
#include <string>

#include "local_mcp/core/ServerRuntime.h"
#include "local_mcp/core/PluginRegistry.h"
#include "local_mcp/mcp/McpRequestHandler.h"

// 启动 stdio 版 MCP 服务，循环处理来自标准输入的 JSON-RPC 请求。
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

    local_mcp::mcp::McpRequestHandler handler(registry);
    std::ios_base::sync_with_stdio(false);
    std::cin.tie(nullptr);

    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty()) {
            continue;
        }

        const auto result = handler.HandleText(line);
        if (!result.has_response) {
            continue;
        }

        std::cout << result.response.dump() << "\n" << std::flush;
    }

    return 0;
}
