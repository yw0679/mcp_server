// 环境传感器插件的公开接口。
// 该头文件声明一个面向 SHT3x I2C 温湿度传感器的工具插件，
// 让板端环境状态可以通过 MCP 对外暴露给上位机查询。
#ifndef LOCAL_MCP_PLUGINS_ENVIRONMENT_SENSOR_ENVIRONMENT_SENSOR_PLUGIN_H
#define LOCAL_MCP_PLUGINS_ENVIRONMENT_SENSOR_ENVIRONMENT_SENSOR_PLUGIN_H

#include "local_mcp/core/ToolPlugin.h"

namespace local_mcp::plugins::environment_sensor {

class EnvironmentSensorPlugin : public ToolPlugin {
public:
    std::vector<ToolDefinition> ListTools() const override;

    bool CallTool(const std::string& name,
                  const nlohmann::json& arguments,
                  ToolCallResult& result) const override;
};

}  // namespace local_mcp::plugins::environment_sensor

#endif
