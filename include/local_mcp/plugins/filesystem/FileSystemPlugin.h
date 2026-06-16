// 文件系统插件的公开接口。
// 该头文件声明对外暴露 find_files 和 read_file 两个工具的插件类型，
// 让本机文件搜索与文本读取能力可以被 registry 注册并提供给 MCP 层。
#ifndef LOCAL_MCP_PLUGINS_FILESYSTEM_FILE_SYSTEM_PLUGIN_H
#define LOCAL_MCP_PLUGINS_FILESYSTEM_FILE_SYSTEM_PLUGIN_H

#include "local_mcp/core/ToolPlugin.h"

namespace local_mcp::plugins::filesystem {

class FileSystemPlugin : public ToolPlugin {
public:
    std::vector<ToolDefinition> ListTools() const override;

    bool CallTool(const std::string& name,
                  const nlohmann::json& arguments,
                  ToolCallResult& result) const override;
};

}  // namespace local_mcp::plugins::filesystem

#endif
