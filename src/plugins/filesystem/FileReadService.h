// 文件读取服务的私有接口。
// 该头文件只在文件系统插件内部使用，声明 read_file 工具的实际执行入口，
// 把参数解析和文本文件读取逻辑从插件门面中拆分出来。
#ifndef LOCAL_MCP_PLUGINS_FILESYSTEM_FILE_READ_SERVICE_H
#define LOCAL_MCP_PLUGINS_FILESYSTEM_FILE_READ_SERVICE_H

#include "nlohmann/json.hpp"
#include "local_mcp/core/ToolPlugin.h"

namespace local_mcp::plugins::filesystem {

// 执行 list_directory 工具，返回目录下满足筛选条件的直接子项。
ToolCallResult RunListDirectory(const nlohmann::json& arguments);
// 执行 read_file 工具，返回文本文件的带行号内容片段。
ToolCallResult RunReadFile(const nlohmann::json& arguments);

}  // namespace local_mcp::plugins::filesystem

#endif
