// 实验工具目录插件的公开接口。
// 该头文件声明一个专门用于 token 实验的大规模工具集合插件，
// 让 server 可以注册可执行的 mock tools 来放大工具 schema 成本。
#ifndef LOCAL_MCP_PLUGINS_EXPERIMENT_EXPERIMENT_TOOL_CATALOG_PLUGIN_H
#define LOCAL_MCP_PLUGINS_EXPERIMENT_EXPERIMENT_TOOL_CATALOG_PLUGIN_H

#include <unordered_set>
#include <vector>

#include "local_mcp/core/ToolPlugin.h"

namespace local_mcp::plugins::experiment {

class ExperimentToolCatalogPlugin : public ToolPlugin {
public:
    explicit ExperimentToolCatalogPlugin(int tool_count = 100);

    std::vector<ToolDefinition> ListTools() const override;

    bool CallTool(const std::string& name,
                  const nlohmann::json& arguments,
                  ToolCallResult& result) const override;

private:
    std::vector<ToolDefinition> tools_;
    std::unordered_set<std::string> tool_names_;
};

}  // namespace local_mcp::plugins::experiment

#endif
