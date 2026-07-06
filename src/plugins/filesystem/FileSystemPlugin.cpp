// 文件系统插件门面实现。
// 该文件负责对外声明文件相关工具的 schema 和描述，
// 并把工具调用转交给文件搜索服务或文件读取服务执行。
#include "local_mcp/plugins/filesystem/FileSystemPlugin.h"

#include "FileReadService.h"
#include "FileSearchService.h"

using json = nlohmann::json;

namespace local_mcp::plugins::filesystem {
namespace {

// 构造简单对象类型 schema，复用于多个文件工具的参数声明。
json BuildObjectSchema(const json& properties,
                       const json& required = json::array()) {
    json schema = {
        {"type", "object"},
        {"properties", properties}
    };
    if (!required.empty()) {
        schema["required"] = required;
    }
    return schema;
}

}  // namespace

// 返回文件系统插件向 MCP 暴露的全部工具定义和入参 schema。
std::vector<ToolDefinition> FileSystemPlugin::ListTools() const {
    return {
        {
            "list_directory",
            "列出指定目录下的直接子项，适合做日志目录巡检、诊断文件检查和配置目录确认。",
            BuildObjectSchema(
                {
                    {"path", {
                        {"type", "string"},
                        {"description", "要查看的目录路径"}
                    }},
                    {"entry_type", {
                        {"type", "string"},
                        {"description", "可选 any、file、directory，默认 any"}
                    }},
                    {"max_entries", {
                        {"type", "integer"},
                        {"description", "最多返回多少项，默认 50，上限 200"}
                    }}
                },
                json::array({"path"})),
            "filesystem",
            {"logs", "diagnostics", "directory", "files"}
        },
        {
            "find_files",
            "按文件名在当前主机上递归搜索文件或目录，适合定位配置、日志和故障现场文件。",
            BuildObjectSchema(
                {
                    {"name", {
                        {"type", "string"},
                        {"description", "要搜索的文件名或目录名"}
                    }},
                    {"start_path", {
                        {"type", "string"},
                        {"description", "搜索起始目录，默认当前用户主目录"}
                    }},
                    {"entry_type", {
                        {"type", "string"},
                        {"description", "可选 any、file、directory，默认 any"}
                    }},
                    {"match_mode", {
                        {"type", "string"},
                        {"description", "可选 exact、contains，默认 contains"}
                    }},
                    {"max_results", {
                        {"type", "integer"},
                        {"description", "最多返回的匹配数量，默认 20，上限 50"}
                    }}
                },
                json::array({"name"})),
            "filesystem",
            {"logs", "config", "diagnostics", "search"}
        },
        {
            "read_file",
            "读取一个文本文件的内容，返回带行号的片段，适合检查配置和诊断日志。",
            BuildObjectSchema(
                {
                    {"path", {
                        {"type", "string"},
                        {"description", "要读取的文件路径"}
                    }},
                    {"start_line", {
                        {"type", "integer"},
                        {"description", "起始行号，默认 1"}
                    }},
                    {"max_lines", {
                        {"type", "integer"},
                        {"description", "最多返回多少行，默认 200，上限 500"}
                    }}
                },
                json::array({"path"})),
            "filesystem",
            {"logs", "config", "diagnostics", "read"}
        }
    };
}

// 按工具名把调用分发到目录列举、搜索或文件读取服务。
bool FileSystemPlugin::CallTool(const std::string& name,
                                const json& arguments,
                                ToolCallResult& result) const {
    if (name == "list_directory") {
        result = RunListDirectory(arguments);
        return true;
    }
    if (name == "find_files") {
        result = RunFindFiles(arguments);
        return true;
    }
    if (name == "read_file") {
        result = RunReadFile(arguments);
        return true;
    }
    return false;
}

}  // namespace local_mcp::plugins::filesystem
