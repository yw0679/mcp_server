// MCP client 工厂实现。
// 该文件负责根据 transport 选择 stdio、HTTP 或 TCP 客户端，
// 并按新的工程目录结构定位对应的 server 可执行文件路径。
#include "local_mcp/client/McpClient.h"

#include <filesystem>
#include <memory>
#include <string>

namespace fs = std::filesystem;

namespace local_mcp {
namespace {

// 把 on/off 风格的测试工具开关转换成 server 子进程参数。
std::string BuildAddTestToolsArgument(const McpServerLaunchOptions& options) {
    return std::string("--add-test-tools=") + (options.add_test_tools ? "on" : "off");
}

// 把实验相关启动选项转换成传给本地 server 的命令行参数。
std::vector<std::string> BuildServerArguments(const McpServerLaunchOptions& options) {
    return {BuildAddTestToolsArgument(options)};
}

// 按“同目录”和“兄弟目录”两种布局构造 server 可执行文件候选路径。
std::vector<fs::path> BuildExecutableCandidates(const fs::path& base_dir,
                                                const std::string& executable_name,
                                                const std::string& sibling_dir) {
    return {
        base_dir / executable_name,
        base_dir.parent_path() / sibling_dir / executable_name
    };
}

// 在候选路径中查找第一个实际存在的可执行文件。
const fs::path* FindExecutable(const std::vector<fs::path>& candidates) {
    for (const auto& candidate : candidates) {
        if (fs::exists(candidate)) {
            return &candidate;
        }
    }
    return nullptr;
}

}  // namespace

// 根据 transport 类型创建对应的 MCP client，并解析本地 server 路径。
std::unique_ptr<McpClient> CreateMcpClient(const std::string& transport,
                                           const std::string& executable_dir,
                                           const McpServerLaunchOptions& server_options,
                                           std::string& error_message) {
    const fs::path base_dir = executable_dir.empty()
        ? fs::current_path()
        : fs::path(executable_dir);
    const std::vector<std::string> server_arguments =
        BuildServerArguments(server_options);

    if (transport == "stdio") {
        const auto candidates = BuildExecutableCandidates(
            base_dir,
            "local_mcp_server_stdio",
            "server_stdio");
        const fs::path* server_path = FindExecutable(candidates);
        if (server_path == nullptr) {
            error_message =
                "Cannot find stdio MCP server executable near: " + base_dir.string();
            return nullptr;
        }
        return std::make_unique<StdioMcpClient>(server_path->string(),
                                                server_arguments);
    }

    if (transport == "http") {
        const auto candidates = BuildExecutableCandidates(
            base_dir,
            "local_mcp_server_http",
            "server_http");
        const fs::path* server_path = FindExecutable(candidates);
        if (server_path == nullptr) {
            error_message =
                "Cannot find HTTP MCP server executable near: " + base_dir.string();
            return nullptr;
        }
        return std::make_unique<HttpMcpClient>(server_path->string(),
                                               server_arguments);
    }

    if (transport == "tcp") {
        const auto candidates = BuildExecutableCandidates(
            base_dir,
            "local_mcp_server_tcp",
            "server_tcp");
        const fs::path* server_path = FindExecutable(candidates);
        if (server_path == nullptr) {
            error_message =
                "Cannot find TCP MCP server executable near: " + base_dir.string();
            return nullptr;
        }
        return std::make_unique<TcpMcpClient>(server_path->string(),
                                              server_arguments);
    }

    error_message = "Unsupported transport: " + transport;
    return nullptr;
}

}  // namespace local_mcp
