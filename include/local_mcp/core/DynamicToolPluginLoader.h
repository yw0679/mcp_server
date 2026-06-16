// 动态 tools 插件加载器接口。
// 该头文件声明 Linux 下扫描 .so、校验 ABI、创建 ToolPlugin 并注册到 registry 的能力，
// 供 stdio/http server 在启动阶段加载运行时插件。
#ifndef LOCAL_MCP_CORE_DYNAMIC_TOOL_PLUGIN_LOADER_H
#define LOCAL_MCP_CORE_DYNAMIC_TOOL_PLUGIN_LOADER_H

#include <filesystem>
#include <string>

#include "local_mcp/core/PluginRegistry.h"

namespace local_mcp {

bool ResolveExecutableDir(std::filesystem::path& executable_dir,
                          std::string& error_message);

bool LoadDynamicToolPlugins(const std::filesystem::path& plugins_dir,
                            bool include_test_plugins,
                            PluginRegistry& registry,
                            std::string& error_message);

}  // namespace local_mcp

#endif
