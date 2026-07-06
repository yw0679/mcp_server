// 设备配置管理插件的公开接口。
// 该头文件声明一个可读取、校验并应用设备配置的工具插件，
// 让上位 AI 可以通过 MCP 对板子配置进行受控管理。
#ifndef LOCAL_MCP_PLUGINS_DEVICE_CONFIG_DEVICE_CONFIG_PLUGIN_H
#define LOCAL_MCP_PLUGINS_DEVICE_CONFIG_DEVICE_CONFIG_PLUGIN_H

#include "local_mcp/core/ToolPlugin.h"

namespace local_mcp::plugins::device_config {

class DeviceConfigPlugin : public ToolPlugin {
public:
    std::vector<ToolDefinition> ListTools() const override;

    bool CallTool(const std::string& name,
                  const nlohmann::json& arguments,
                  ToolCallResult& result) const override;
};

}  // namespace local_mcp::plugins::device_config

#endif
