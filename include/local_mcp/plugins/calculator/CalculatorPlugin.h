// 计算器插件的公开接口。
// 该头文件声明一个简单的四则运算工具插件，
// 让本地 MCP server 可以通过动态插件方式暴露计算能力。
#ifndef LOCAL_MCP_PLUGINS_CALCULATOR_CALCULATOR_PLUGIN_H
#define LOCAL_MCP_PLUGINS_CALCULATOR_CALCULATOR_PLUGIN_H

#include "local_mcp/core/ToolPlugin.h"

namespace local_mcp::plugins::calculator {

class CalculatorPlugin : public ToolPlugin {
public:
    std::vector<ToolDefinition> ListTools() const override;

    bool CallTool(const std::string& name,
                  const nlohmann::json& arguments,
                  ToolCallResult& result) const override;
};

}  // namespace local_mcp::plugins::calculator

#endif
