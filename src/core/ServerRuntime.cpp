// 服务端共享启动辅助实现。
// 该文件负责解析统一命令行、注册动态插件并导出工具清单，
// 避免 stdio / http / tcp 三个入口重复维护同一套逻辑。
#include "local_mcp/core/ServerRuntime.h"

#include <cstdlib>
#include <filesystem>
#include <sstream>
#include <string>

#include "local_mcp/core/DynamicToolPluginLoader.h"

namespace local_mcp {
namespace {

constexpr char kAddTestToolsEnv[] = "LOCAL_MCP_SERVER_ADD_TEST_TOOLS";
constexpr char kConfigPathEnv[] = "LOCAL_MCP_DEVICE_CONFIG_PATH";
constexpr char kPluginDirEnv[] = "LOCAL_MCP_PLUGIN_DIR";
constexpr char kLogLevelEnv[] = "LOCAL_MCP_LOG_LEVEL";

bool IsAllowedLogLevel(const std::string& value) {
    return value == "debug" ||
        value == "info" ||
        value == "warn" ||
        value == "error";
}

}  // namespace

bool ParseServerOptions(int argc,
                        char** argv,
                        ServerOptions& options,
                        std::string& error_message) {
    options = ServerOptions{};
    error_message.clear();
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--version") {
            options.print_version = true;
            continue;
        }
        if (arg == "--dump-tools-json") {
            options.dump_tools_json = true;
            continue;
        }
        if (arg.rfind("--config=", 0) == 0) {
            options.config_path = arg.substr(std::string("--config=").size());
            continue;
        }
        if (arg.rfind("--plugins-dir=", 0) == 0) {
            options.plugins_dir = arg.substr(std::string("--plugins-dir=").size());
            continue;
        }
        if (arg.rfind("--log-level=", 0) == 0) {
            options.log_level = arg.substr(std::string("--log-level=").size());
            if (!IsAllowedLogLevel(options.log_level)) {
                error_message = "Invalid log level: " + options.log_level;
                return false;
            }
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
    ::setenv(kLogLevelEnv, options.log_level.c_str(), 1);
    const std::string config_path = options.config_path.empty()
        ? LOCAL_MCP_DEFAULT_CONFIG_PATH
        : options.config_path;
    ::setenv(kConfigPathEnv, config_path.c_str(), 1);
    if (!options.plugins_dir.empty()) {
        ::setenv(kPluginDirEnv, options.plugins_dir.c_str(), 1);
    }
}

bool RegisterPlugins(PluginRegistry& registry,
                     const ServerOptions& options,
                     std::string& error_message) {
    std::filesystem::path executable_dir;
    if (!ResolveExecutableDir(executable_dir, error_message)) {
        error_message = "Failed to resolve executable directory: " + error_message;
        return false;
    }

    const std::filesystem::path plugins_dir = options.plugins_dir.empty()
        ? executable_dir / "plugins"
        : std::filesystem::path(options.plugins_dir);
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
        nlohmann::json tool_json = {
            {"name", tool.name},
            {"description", tool.description}
        };
        if (!tool.category.empty()) {
            tool_json["category"] = tool.category;
        }
        if (!tool.keywords.empty()) {
            tool_json["keywords"] = tool.keywords;
        }
        tools.push_back(std::move(tool_json));
    }

    return {
        {"tool_count", tools.size()},
        {"tools", tools}
    };
}

std::string GetServerVersionString() {
    std::ostringstream oss;
    oss << "local_mcp " << LOCAL_MCP_VERSION;
    return oss.str();
}

}  // namespace local_mcp
