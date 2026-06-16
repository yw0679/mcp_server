// 文件读取服务实现。
// 该文件负责解析 read_file 参数、检测路径类型与二进制文件，
// 并按起始行和最大行数返回带行号的文本片段。
#include "FileReadService.h"

#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>

using json = nlohmann::json;

namespace fs = std::filesystem;

namespace local_mcp::plugins::filesystem {
namespace {

constexpr int kDefaultStartLine = 1;
constexpr int kDefaultMaxLines = 200;
constexpr int kMaxLinesLimit = 500;
constexpr int kDefaultMaxEntries = 50;
constexpr int kMaxEntriesLimit = 200;

struct ReadFileOptions {
    fs::path path;
    int start_line = kDefaultStartLine;
    int max_lines = kDefaultMaxLines;
};

struct ListDirectoryOptions {
    fs::path path;
    std::string entry_type = "any";
    int max_entries = kDefaultMaxEntries;
};

// 去掉参数字符串首尾空白，避免把空格误当成有效路径。
std::string Trim(std::string value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return "";
    }
    const auto last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}

// 解析并限制正整数参数，统一处理默认值和错误提示。
bool ParsePositiveInt(const json& object,
                      const char* key,
                      int default_value,
                      int max_value,
                      int& value,
                      ToolCallResult& result) {
    value = default_value;
    if (!object.contains(key)) {
        return true;
    }
    if (!object[key].is_number_integer()) {
        result.is_error = true;
        result.text = std::string("参数错误: ") + key + " 必须是正整数。";
        return false;
    }

    const int parsed = object[key].get<int>();
    if (parsed <= 0) {
        result.is_error = true;
        result.text = std::string("参数错误: ") + key + " 必须是正整数。";
        return false;
    }

    value = std::min(parsed, max_value);
    return true;
}

// 解析 read_file 请求参数，并填充读取起始行与最大返回行数。
bool ParseReadFileOptions(const json& arguments,
                          ReadFileOptions& options,
                          ToolCallResult& result) {
    if (!arguments.contains("path") || !arguments["path"].is_string()) {
        result.is_error = true;
        result.text = "参数错误: path 必须是非空字符串。";
        return false;
    }

    const std::string path = Trim(arguments["path"].get<std::string>());
    if (path.empty()) {
        result.is_error = true;
        result.text = "参数错误: path 不能为空。";
        return false;
    }
    options.path = path;

    return ParsePositiveInt(arguments,
                            "start_line",
                            kDefaultStartLine,
                            std::numeric_limits<int>::max(),
                            options.start_line,
                            result) &&
           ParsePositiveInt(arguments,
                            "max_lines",
                            kDefaultMaxLines,
                            kMaxLinesLimit,
                            options.max_lines,
                            result);
}

// 解析 list_directory 请求参数，并校验条目类型与返回数量。
bool ParseListDirectoryOptions(const json& arguments,
                               ListDirectoryOptions& options,
                               ToolCallResult& result) {
    if (!arguments.contains("path") || !arguments["path"].is_string()) {
        result.is_error = true;
        result.text = "参数错误: path 必须是非空字符串。";
        return false;
    }

    const std::string path = Trim(arguments["path"].get<std::string>());
    if (path.empty()) {
        result.is_error = true;
        result.text = "参数错误: path 不能为空。";
        return false;
    }
    options.path = path;

    if (arguments.contains("entry_type")) {
        if (!arguments["entry_type"].is_string()) {
            result.is_error = true;
            result.text = "参数错误: entry_type 必须是字符串。";
            return false;
        }
        options.entry_type = arguments["entry_type"].get<std::string>();
        if (options.entry_type != "any" &&
            options.entry_type != "file" &&
            options.entry_type != "directory") {
            result.is_error = true;
            result.text = "参数错误: entry_type 只能是 any、file 或 directory。";
            return false;
        }
    }

    return ParsePositiveInt(arguments,
                            "max_entries",
                            kDefaultMaxEntries,
                            kMaxEntriesLimit,
                            options.max_entries,
                            result);
}

// 通过检查前几个字节里是否含有空字符，粗略判断文件是否为二进制。
bool LooksBinary(std::ifstream& stream) {
    char buffer[4096];
    stream.read(buffer, sizeof(buffer));
    const std::streamsize count = stream.gcount();
    stream.clear();
    stream.seekg(0, std::ios::beg);

    for (std::streamsize i = 0; i < count; ++i) {
        if (buffer[i] == '\0') {
            return true;
        }
    }
    return false;
}

}  // namespace

// 列出指定目录的直接子项，并按类型和数量限制返回绝对路径。
ToolCallResult RunListDirectory(const json& arguments) {
    ToolCallResult result;
    ListDirectoryOptions options;
    if (!ParseListDirectoryOptions(arguments, options, result)) {
        return result;
    }

    std::error_code ec;
    const fs::path absolute_path = fs::absolute(options.path, ec);
    if (ec || !fs::exists(absolute_path, ec) || ec) {
        result.is_error = true;
        result.text = "列目录失败: 目录不存在。";
        return result;
    }
    if (!fs::is_directory(absolute_path, ec) || ec) {
        result.is_error = true;
        result.text = "列目录失败: path 必须指向目录。";
        return result;
    }

    std::vector<std::pair<std::string, fs::path>> entries;
    for (fs::directory_iterator it(
             absolute_path,
             fs::directory_options::skip_permission_denied,
             ec),
         end;
         it != end && static_cast<int>(entries.size()) < options.max_entries;
         it.increment(ec)) {
        if (ec) {
            ec.clear();
            continue;
        }

        const auto& entry = *it;
        std::error_code type_ec;
        const bool is_file = entry.is_regular_file(type_ec);
        type_ec.clear();
        const bool is_directory = entry.is_directory(type_ec);
        type_ec.clear();

        std::string type = "other";
        if (is_file) {
            type = "file";
        } else if (is_directory) {
            type = "directory";
        } else if (entry.is_symlink(type_ec)) {
            type = "symlink";
        }

        if (options.entry_type == "file" && type != "file") {
            continue;
        }
        if (options.entry_type == "directory" && type != "directory") {
            continue;
        }
        if (options.entry_type == "any" &&
            type != "file" &&
            type != "directory") {
            continue;
        }

        entries.emplace_back(type, fs::absolute(entry.path(), type_ec));
    }

    std::sort(entries.begin(), entries.end(),
              [](const auto& left, const auto& right) {
                  return left.second.filename().string() < right.second.filename().string();
              });

    std::ostringstream oss;
    oss << "目录: " << absolute_path.string() << "\n";
    if (entries.empty()) {
        oss << "当前筛选条件下没有可返回的内容。";
        result.text = oss.str();
        return result;
    }

    oss << "共返回 " << entries.size() << " 项:\n";
    for (const auto& entry : entries) {
        oss << "- [" << entry.first << "] "
            << entry.second.filename().string()
            << " -> " << entry.second.string() << "\n";
    }
    result.text = oss.str();
    return result;
}

// 读取指定文本文件的片段内容，并附带原始行号返回。
ToolCallResult RunReadFile(const json& arguments) {
    ToolCallResult result;
    ReadFileOptions options;
    if (!ParseReadFileOptions(arguments, options, result)) {
        return result;
    }

    std::error_code ec;
    const fs::path absolute_path = fs::absolute(options.path, ec);
    if (ec || !fs::exists(absolute_path, ec) || ec) {
        result.is_error = true;
        result.text = "读取失败: 文件不存在。";
        return result;
    }
    if (!fs::is_regular_file(absolute_path, ec) || ec) {
        result.is_error = true;
        result.text = "读取失败: path 必须指向普通文件。";
        return result;
    }

    std::ifstream stream(absolute_path);
    if (!stream.is_open()) {
        result.is_error = true;
        result.text = "读取失败: 无法打开文件。";
        return result;
    }
    if (LooksBinary(stream)) {
        result.is_error = true;
        result.text = "读取失败: 当前只支持读取文本文件。";
        return result;
    }

    std::ostringstream oss;
    oss << "文件: " << absolute_path.string() << "\n";

    std::string line;
    int current_line = 0;
    int emitted = 0;
    bool truncated = false;

    while (std::getline(stream, line)) {
        ++current_line;
        if (current_line < options.start_line) {
            continue;
        }
        if (emitted >= options.max_lines) {
            truncated = true;
            break;
        }
        oss << current_line << " | " << line << "\n";
        ++emitted;
    }

    if (emitted == 0) {
        result.is_error = true;
        result.text = "读取失败: start_line 超出了文件总行数。";
        return result;
    }

    if (truncated) {
        oss << "已截断: 最多返回 " << options.max_lines << " 行。";
    }
    result.text = oss.str();
    return result;
}

}  // namespace local_mcp::plugins::filesystem
