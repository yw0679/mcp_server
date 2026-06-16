// 文件搜索服务的私有接口。
// 该头文件只在文件系统插件内部使用，声明 find_files 工具的实际执行入口，
// 把目录遍历与匹配逻辑从插件门面中拆分出来。
#ifndef LOCAL_MCP_PLUGINS_FILESYSTEM_FILE_SEARCH_SERVICE_H
#define LOCAL_MCP_PLUGINS_FILESYSTEM_FILE_SEARCH_SERVICE_H

#include "nlohmann/json.hpp"
#include "local_mcp/core/ToolPlugin.h"

namespace local_mcp::plugins::filesystem {

// 执行 find_files 工具，递归搜索匹配名称的文件或目录。
ToolCallResult RunFindFiles(const nlohmann::json& arguments);

}  // namespace local_mcp::plugins::filesystem

#endif
