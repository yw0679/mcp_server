// 动态 tools 插件 ABI 定义。
// 该头文件声明 server 与 .so 插件之间共享的最小 C ABI，
// 用于在运行时通过 dlsym 获取插件元数据与实例工厂函数。
#ifndef LOCAL_MCP_CORE_DYNAMIC_TOOL_PLUGIN_API_H
#define LOCAL_MCP_CORE_DYNAMIC_TOOL_PLUGIN_API_H

#include "local_mcp/core/ToolPlugin.h"

namespace local_mcp {

constexpr int kDynamicToolPluginApiVersion = 1;

    struct DynamicToolPluginApi {
    int api_version;
    const char* plugin_id;
    bool is_test_plugin;
    ToolPlugin* (*create_plugin)();
    void (*destroy_plugin)(ToolPlugin* plugin);
};

}  // namespace local_mcp

#endif
