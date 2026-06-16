// 服务端共享启动辅助实现。
// 该文件负责解析统一命令行、注册动态插件并导出工具清单，
// 避免 stdio / http / tcp 三个入口重复维护同一套逻辑。
#include "local_mcp/core/ServerRuntime.h"

#include <cstdlib>
#include <filesystem>
#include <string>

#include "local_mcp/core/DynamicToolPluginLoader.h"

namespace local_mcp {
namespace {

constexpr char kAddTestToolsEnv[] = "LOCAL_MCP_SERVER_ADD_TEST_TOOLS";

}  // namespace

bool ParseServerOptions(int argc,
                        char** argv,
                        ServerOptions& options,
                        std::string& error_message) {
    options = ServerOptions{};
    error_message.clear();
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--dump-tools-json") {
            options.dump_tools_json = true;
            continue;
        }
        if (arg.rfind("--add-test-tools=", 0) == 0) {
            const std::string value =
                arg.substr(std::string("--add-test-tools=").size());
            if (value == "on") {
                options.add_test_tools = true;
            } else if (value == "off") {
                options.add_test_tools = false;
            } else {
                error_message = "Invalid add-test-tools value: " + value;
                return false;
            }
            continue;
        }

        error_message = "Unknown argument: " + arg;
        return false;
    }

    return true;
}

void ApplyRuntimeEnvironment(const ServerOptions& options) {
    ::setenv(kAddTestToolsEnv, options.add_test_tools ? "on" : "off", 1);
}

bool RegisterPlugins(PluginRegistry& registry,
                     const ServerOptions& options,
                     std::string& error_message) {
    std::filesystem::path executable_dir;
    if (!ResolveExecutableDir(executable_dir, error_message)) {
        error_message = "Failed to resolve executable directory: " + error_message;
        return false;
    }

    const std::filesystem::path plugins_dir = executable_dir / "plugins";
    if (!LoadDynamicToolPlugins(
            plugins_dir,
            options.add_test_tools,
            registry,
            error_message)) {
        error_message = "Failed to load dynamic plugins: " + error_message;
        return false;
    }
    return true;
}

nlohmann::json BuildToolInventoryJson(const PluginRegistry& registry) {
    nlohmann::json tools = nlohmann::json::array();
    for (const auto& tool : registry.ListTools()) {
        tools.push_back({
            {"name", tool.name},
            {"description", tool.description}
        });
    }

    return {
        {"tool_count", tools.size()},
        {"tools", tools}
    };
}

}  // namespace local_mcp
