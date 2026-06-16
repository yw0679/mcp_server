// 测试工具动态插件导出桥接。
// 该文件负责向 server 暴露统一的 C ABI 入口，
// 让 experiment_tools 插件可以通过 dlopen/dlsym 被运行时加载。
#include "local_mcp/core/DynamicToolPluginApi.h"
#include "local_mcp/plugins/experiment/ExperimentToolCatalogPlugin.h"

namespace {

local_mcp::ToolPlugin* CreateExperimentPlugin() {
    return new local_mcp::plugins::experiment::ExperimentToolCatalogPlugin(100);
}

void DestroyExperimentPlugin(local_mcp::ToolPlugin* plugin) {
    delete plugin;
}

const local_mcp::DynamicToolPluginApi kExperimentPluginApi = {
    local_mcp::kDynamicToolPluginApiVersion,
    "experiment_tools",
    true,
    &CreateExperimentPlugin,
    &DestroyExperimentPlugin
};

}  // namespace

extern "C" const local_mcp::DynamicToolPluginApi* local_mcp_get_tool_plugin_api() {
    return &kExperimentPluginApi;
}
