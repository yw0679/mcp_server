// 环境传感器动态插件导出桥接。
// 该文件负责向 server 暴露统一的 C ABI 入口，
// 让 environment_sensor 插件可以通过 dlopen/dlsym 被运行时加载。
#include "local_mcp/core/DynamicToolPluginApi.h"
#include "local_mcp/plugins/environment_sensor/EnvironmentSensorPlugin.h"

namespace {

local_mcp::ToolPlugin* CreateEnvironmentSensorPlugin() {
    return new local_mcp::plugins::environment_sensor::EnvironmentSensorPlugin();
}

void DestroyEnvironmentSensorPlugin(local_mcp::ToolPlugin* plugin) {
    delete plugin;
}

const local_mcp::DynamicToolPluginApi kEnvironmentSensorPluginApi = {
    local_mcp::kDynamicToolPluginApiVersion,
    "environment_sensor",
    false,
    &CreateEnvironmentSensorPlugin,
    &DestroyEnvironmentSensorPlugin
};

}  // namespace

extern "C" const local_mcp::DynamicToolPluginApi* local_mcp_get_tool_plugin_api() {
    return &kEnvironmentSensorPluginApi;
}
