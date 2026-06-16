// 插件注册中心的公开接口。
// 该头文件定义插件注册、工具汇总和按工具名分发调用的能力，
// 用于把多个进程内工具插件统一暴露给 MCP 协议层。
#ifndef LOCAL_MCP_CORE_PLUGIN_REGISTRY_H
#define LOCAL_MCP_CORE_PLUGIN_REGISTRY_H

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "local_mcp/core/ToolPlugin.h"

namespace local_mcp {

class PluginRegistry {
public:
    bool RegisterPlugin(std::unique_ptr<ToolPlugin> plugin,
                        std::string& error_message);

    std::vector<ToolDefinition> ListTools() const;

    bool CallTool(const std::string& name,
                  const nlohmann::json& arguments,
                  ToolCallResult& result,
                  std::string& error_message) const;

private:
    std::vector<ToolDefinition> tools_;
    std::vector<std::unique_ptr<ToolPlugin>> plugins_;
    std::unordered_map<std::string, const ToolPlugin*> tool_to_plugin_;
};

}  // namespace local_mcp

#endif
