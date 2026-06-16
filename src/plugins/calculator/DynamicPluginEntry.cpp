// 计算器动态插件导出桥接。
// 该文件负责向 server 暴露统一的 C ABI 入口，
// 让 calculator 插件可以通过 dlopen/dlsym 被运行时加载。
#include "local_mcp/core/DynamicToolPluginApi.h"
#include "local_mcp/plugins/calculator/CalculatorPlugin.h"

namespace {

local_mcp::ToolPlugin* CreateCalculatorPlugin() {
    return new local_mcp::plugins::calculator::CalculatorPlugin();
}

void DestroyCalculatorPlugin(local_mcp::ToolPlugin* plugin) {
    delete plugin;
}

const local_mcp::DynamicToolPluginApi kCalculatorPluginApi = {
    local_mcp::kDynamicToolPluginApiVersion,
    "calculator",
    false,
    &CreateCalculatorPlugin,
    &DestroyCalculatorPlugin
};

}  // namespace

extern "C" const local_mcp::DynamicToolPluginApi* local_mcp_get_tool_plugin_api() {
    return &kCalculatorPluginApi;
}
