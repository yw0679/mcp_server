// MCP 工具插件协议定义。
// 该头文件声明工具描述、工具调用结果和 ToolPlugin 抽象接口，
// 让不同插件都能以统一方式向 registry 暴露工具并执行调用。
#ifndef LOCAL_MCP_CORE_TOOL_PLUGIN_H
#define LOCAL_MCP_CORE_TOOL_PLUGIN_H

#include <string>
#include <vector>

#include "nlohmann/json.hpp"

namespace local_mcp {

struct ToolDefinition {
    std::string name;
    std::string description;
    nlohmann::json input_schema;
    std::string category;//分类
    std::vector<std::string> keywords;//标签
};

struct ToolCallResult {
    bool is_error = false;
    std::string text;
};

class ToolPlugin {
public:
    virtual ~ToolPlugin() = default;

    virtual std::vector<ToolDefinition> ListTools() const = 0;
    virtual bool CallTool(const std::string& name,
                          const nlohmann::json& arguments,
                          ToolCallResult& result) const = 0;
};

}  // namespace local_mcp

#endif
