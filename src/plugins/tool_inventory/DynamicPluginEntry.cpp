// 工具盘点动态插件导出桥接。
// 该文件负责向 server 暴露统一的 C ABI 入口，
// 让 tool_inventory 插件可以通过 dlopen/dlsym 被运行时加载。
#include "local_mcp/core/DynamicToolPluginApi.h"
#include "local_mcp/plugins/tool_inventory/ToolInventoryPlugin.h"

namespace {

local_mcp::ToolPlugin* CreateToolInventoryPlugin() {
    return new local_mcp::plugins::tool_inventory::ToolInventoryPlugin();
}

void DestroyToolInventoryPlugin(local_mcp::ToolPlugin* plugin) {
    delete plugin;
}

const local_mcp::DynamicToolPluginApi kToolInventoryPluginApi = {
    local_mcp::kDynamicToolPluginApiVersion,
    "tool_inventory",
    false,
    &CreateToolInventoryPlugin,
    &DestroyToolInventoryPlugin
};

}  // namespace

extern "C" const local_mcp::DynamicToolPluginApi* local_mcp_get_tool_plugin_api() {
    return &kToolInventoryPluginApi;
}
