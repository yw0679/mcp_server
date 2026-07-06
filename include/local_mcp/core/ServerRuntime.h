// 服务端共享启动辅助接口。
// 该头文件集中封装 server 进程的公共启动选项解析、插件加载与工具导出逻辑，
// 供 stdio / http / tcp 三种入口复用。
#ifndef LOCAL_MCP_CORE_SERVER_RUNTIME_H
#define LOCAL_MCP_CORE_SERVER_RUNTIME_H

#include <string>

#include "nlohmann/json.hpp"
#include "local_mcp/core/PluginRegistry.h"

namespace local_mcp {

struct ServerOptions {
    bool add_test_tools = false;
    bool dump_tools_json = false;
    bool print_version = false;
    std::string config_path;
    std::string plugins_dir;
    std::string log_level = "info";
};

bool ParseServerOptions(int argc,
                        char** argv,
                        ServerOptions& options,
                        std::string& error_message);

void ApplyRuntimeEnvironment(const ServerOptions& options);

bool RegisterPlugins(PluginRegistry& registry,
                     const ServerOptions& options,
                     std::string& error_message);

nlohmann::json BuildToolInventoryJson(const PluginRegistry& registry);
std::string GetServerVersionString();

}  // namespace local_mcp

#endif
