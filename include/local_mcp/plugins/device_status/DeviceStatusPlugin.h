// 设备状态采集插件的公开接口。
// 该头文件声明一个面向嵌入式 Linux 设备的状态工具插件，
// 让板子运行态、资源占用和网络摘要可以通过 MCP 对外暴露。
#ifndef LOCAL_MCP_PLUGINS_DEVICE_STATUS_DEVICE_STATUS_PLUGIN_H
#define LOCAL_MCP_PLUGINS_DEVICE_STATUS_DEVICE_STATUS_PLUGIN_H

#include "local_mcp/core/ToolPlugin.h"

namespace local_mcp::plugins::device_status {

class DeviceStatusPlugin : public ToolPlugin {
public:
    std::vector<ToolDefinition> ListTools() const override;

    bool CallTool(const std::string& name,
                  const nlohmann::json& arguments,
                  ToolCallResult& result) const override;
};

}  // namespace local_mcp::plugins::device_status

#endif
