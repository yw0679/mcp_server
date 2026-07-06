// 设备配置动态插件导出桥接。
// 该文件负责向 server 暴露统一的 C ABI 入口，
// 让 device_config 插件可以通过 dlopen/dlsym 被运行时加载。
#include "local_mcp/core/DynamicToolPluginApi.h"
#include "local_mcp/plugins/device_config/DeviceConfigPlugin.h"

namespace {

local_mcp::ToolPlugin* CreateDeviceConfigPlugin() {
    return new local_mcp::plugins::device_config::DeviceConfigPlugin();
}

void DestroyDeviceConfigPlugin(local_mcp::ToolPlugin* plugin) {
    delete plugin;
}

const local_mcp::DynamicToolPluginApi kDeviceConfigPluginApi = {
    local_mcp::kDynamicToolPluginApiVersion,
    "device_config",
    false,
    &CreateDeviceConfigPlugin,
    &DestroyDeviceConfigPlugin
};

}  // namespace

extern "C" const local_mcp::DynamicToolPluginApi* local_mcp_get_tool_plugin_api() {
    return &kDeviceConfigPluginApi;
}
