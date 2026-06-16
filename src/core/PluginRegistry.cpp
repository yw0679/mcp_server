// 插件注册中心实现。
// 该文件负责接收进程内插件注册、检测重复工具名，
// 并在运行时按工具名把调用分发到对应插件实例。
#include "local_mcp/core/PluginRegistry.h"

#include <utility>

namespace local_mcp {

// 注册一个插件，并把它声明的工具名映射到对应实例。
bool PluginRegistry::RegisterPlugin(std::unique_ptr<ToolPlugin> plugin,
                                    std::string& error_message) {
    if (plugin == nullptr) {
        error_message = "Cannot register a null plugin.";
        return false;
    }

    const auto definitions = plugin->ListTools();
    for (const auto& tool : definitions) {
        if (tool.name.empty()) {
            error_message = "Tool name cannot be empty.";
            return false;
        }
        if (tool_to_plugin_.count(tool.name) > 0) {
            error_message = "Duplicate tool registered: " + tool.name;
            return false;
        }
    }

    ToolPlugin* plugin_ptr = plugin.get();
    plugins_.push_back(std::move(plugin));
    for (const auto& tool : definitions) {
        tools_.push_back(tool);
        tool_to_plugin_.emplace(tool.name, plugin_ptr);
    }

    return true;
}

// 返回当前所有已注册插件汇总出的工具定义列表。
std::vector<ToolDefinition> PluginRegistry::ListTools() const {
    return tools_;
}

// 按工具名查找对应插件，并把调用转发给具体插件实现。
bool PluginRegistry::CallTool(const std::string& name,
                              const nlohmann::json& arguments,
                              ToolCallResult& result,
                              std::string& error_message) const {
    const auto it = tool_to_plugin_.find(name);
    if (it == tool_to_plugin_.end()) {
        error_message = "Unknown tool: " + name;
        return false;
    }

    if (!it->second->CallTool(name, arguments, result)) {
        error_message = "Tool dispatch failed for: " + name;
        return false;
    }

    return true;
}

}  // namespace local_mcp
