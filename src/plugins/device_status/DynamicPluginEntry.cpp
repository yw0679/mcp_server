// 设备状态动态插件导出桥接。
// 该文件负责向 server 暴露统一的 C ABI 入口，
// 让 device_status 插件可以通过 dlopen/dlsym 被运行时加载。
#include "local_mcp/core/DynamicToolPluginApi.h"
#include "local_mcp/plugins/device_status/DeviceStatusPlugin.h"

namespace {

local_mcp::ToolPlugin* CreateDeviceStatusPlugin() {
    return new local_mcp::plugins::device_status::DeviceStatusPlugin();
}

void DestroyDeviceStatusPlugin(local_mcp::ToolPlugin* plugin) {
    delete plugin;
}

const local_mcp::DynamicToolPluginApi kDeviceStatusPluginApi = {
    local_mcp::kDynamicToolPluginApiVersion,
    "device_status",
    false,
    &CreateDeviceStatusPlugin,
    &DestroyDeviceStatusPlugin
};

}  // namespace

extern "C" const local_mcp::DynamicToolPluginApi* local_mcp_get_tool_plugin_api() {
    return &kDeviceStatusPluginApi;
}
