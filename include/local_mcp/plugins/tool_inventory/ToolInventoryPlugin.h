// 工具盘点插件的公开接口。
// 该头文件声明一个可查询当前已加载工具数量与名称的插件类型，
// 让模型可以通过专用工具拿到真实工具清单，而不是依赖上下文猜测。
#ifndef LOCAL_MCP_PLUGINS_TOOL_INVENTORY_TOOL_INVENTORY_PLUGIN_H
#define LOCAL_MCP_PLUGINS_TOOL_INVENTORY_TOOL_INVENTORY_PLUGIN_H

#include "local_mcp/core/ToolPlugin.h"

namespace local_mcp::plugins::tool_inventory {

class ToolInventoryPlugin : public ToolPlugin {
public:
    std::vector<ToolDefinition> ListTools() const override;

    bool CallTool(const std::string& name,
                  const nlohmann::json& arguments,
                  ToolCallResult& result) const override;
};

}  // namespace local_mcp::plugins::tool_inventory

#endif
