// 文件搜索服务实现。
// 该文件负责解析 find_files 参数、递归遍历目录树、过滤符号链接和权限错误，
// 并输出命中的绝对路径及条目类型。
#include "FileSearchService.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

using json = nlohmann::json;

namespace fs = std::filesystem;

namespace local_mcp::plugins::filesystem {
namespace {

constexpr int kDefaultMaxResults = 20;
constexpr int kMaxResultsLimit = 50;

struct FindFilesOptions {
    std::string name;
    fs::path start_path;
    std::string entry_type = "any";
    std::string match_mode = "contains";
    int max_results = kDefaultMaxResults;
};

struct SearchMatch {
    std::string type;
    fs::path path;
};

// 选取默认搜索根目录，优先使用当前用户主目录。
std::string GetDefaultSearchRoot() {
    const char* home = std::getenv("HOME");
    if (home != nullptr && *home != '\0') {
        return home;
    }
    return fs::current_path().string();
}

// 去掉搜索参数首尾空白，避免空格影响匹配行为。
std::string Trim(std::string value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return "";
    }
    const auto last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}

// 解析并裁剪正整数参数，统一搜索服务的数量限制逻辑。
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

// 解析 find_files 参数，校验起始目录、匹配模式和返回数量。
bool ParseFindFilesOptions(const json& arguments,
                           FindFilesOptions& options,
                           ToolCallResult& result) {
    if (!arguments.contains("name") || !arguments["name"].is_string()) {
        result.is_error = true;
        result.text = "参数错误: name 必须是非空字符串。";
        return false;
    }

    options.name = Trim(arguments["name"].get<std::string>());
    if (options.name.empty()) {
        result.is_error = true;
        result.text = "参数错误: name 不能为空。";
        return false;
    }

    options.start_path = GetDefaultSearchRoot();
    if (arguments.contains("start_path")) {
        if (!arguments["start_path"].is_string()) {
            result.is_error = true;
            result.text = "参数错误: start_path 必须是字符串。";
            return false;
        }
        const std::string start_path = Trim(arguments["start_path"].get<std::string>());
        if (start_path.empty()) {
            result.is_error = true;
            result.text = "参数错误: start_path 不能为空字符串。";
            return false;
        }
        options.start_path = start_path;
    }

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

    if (arguments.contains("match_mode")) {
        if (!arguments["match_mode"].is_string()) {
            result.is_error = true;
            result.text = "参数错误: match_mode 必须是字符串。";
            return false;
        }
        options.match_mode = arguments["match_mode"].get<std::string>();
        if (options.match_mode != "exact" && options.match_mode != "contains") {
            result.is_error = true;
            result.text = "参数错误: match_mode 只能是 exact 或 contains。";
            return false;
        }
    }

    return ParsePositiveInt(arguments,
                            "max_results",
                            kDefaultMaxResults,
                            kMaxResultsLimit,
                            options.max_results,
                            result);
}

// 根据目录项实际类型返回统一的文本标签。
std::string DetectEntryType(const fs::directory_entry& entry) {
    std::error_code ec;
    if (entry.is_regular_file(ec)) {
        return "file";
    }
    if (entry.is_directory(ec)) {
        return "directory";
    }
    if (entry.is_symlink(ec)) {
        return "symlink";
    }
    return "other";
}

// 判断当前目录项是否符合 file/directory/any 类型筛选条件。
bool MatchesType(const fs::directory_entry& entry,
                 const std::string& entry_type) {
    std::error_code ec;
    const bool is_file = entry.is_regular_file(ec);
    ec.clear();
    const bool is_directory = entry.is_directory(ec);

    if (entry_type == "any") {
        return is_file || is_directory;
    }
    if (entry_type == "file") {
        return is_file;
    }
    return is_directory;
}

// 根据 exact 或 contains 模式判断目录项名称是否命中。
bool MatchesName(const std::string& entry_name,
                 const FindFilesOptions& options) {
    if (options.match_mode == "exact") {
        return entry_name == options.name;
    }
    return entry_name.find(options.name) != std::string::npos;
}

// 递归遍历目录树，收集满足名称与类型条件的匹配结果。
std::vector<SearchMatch> SearchFiles(const FindFilesOptions& options,
                                     ToolCallResult& result) {
    std::vector<SearchMatch> matches;
    std::error_code ec;

    if (!fs::exists(options.start_path, ec) || ec) {
        result.is_error = true;
        result.text = "搜索失败: 起始目录不存在。";
        return matches;
    }
    if (!fs::is_directory(options.start_path, ec) || ec) {
        result.is_error = true;
        result.text = "搜索失败: start_path 必须是目录。";
        return matches;
    }

    const fs::path absolute_start = fs::absolute(options.start_path, ec);
    if (!ec && MatchesName(absolute_start.filename().string(), options)) {
        const bool root_is_dir = fs::is_directory(absolute_start, ec);
        ec.clear();
        if ((options.entry_type == "any" || options.entry_type == "directory") &&
            root_is_dir) {
            matches.push_back({"directory", absolute_start});
        }
    }

    fs::recursive_directory_iterator it(
        options.start_path,
        fs::directory_options::skip_permission_denied,
        ec);
    fs::recursive_directory_iterator end;
    if (ec) {
        result.is_error = true;
        result.text = "搜索失败: 无法遍历起始目录。";
        return {};
    }

    for (; it != end && static_cast<int>(matches.size()) < options.max_results;
         it.increment(ec)) {
        if (ec) {
            ec.clear();
            continue;
        }

        const auto& entry = *it;
        const auto status = entry.symlink_status(ec);
        if (ec) {
            ec.clear();
            continue;
        }
        if (fs::is_symlink(status)) {
            continue;
        }
        if (!MatchesType(entry, options.entry_type)) {
            continue;
        }
        if (!MatchesName(entry.path().filename().string(), options)) {
            continue;
        }

        const fs::path absolute_path = fs::absolute(entry.path(), ec);
        if (ec) {
            ec.clear();
            continue;
        }
        matches.push_back({DetectEntryType(entry), absolute_path});
    }

    return matches;
}

}  // namespace

// 执行 find_files 工具，并把匹配项整理成可读文本结果。
ToolCallResult RunFindFiles(const json& arguments) {
    ToolCallResult result;
    FindFilesOptions options;
    if (!ParseFindFilesOptions(arguments, options, result)) {
        return result;
    }

    const auto matches = SearchFiles(options, result);
    if (result.is_error) {
        return result;
    }

    std::ostringstream oss;
    if (matches.empty()) {
        oss << "未找到匹配项。"
            << "\nname=" << options.name
            << "\nstart_path=" << fs::absolute(options.start_path).string();
        result.text = oss.str();
        return result;
    }

    oss << "找到 " << matches.size() << " 个匹配项：\n";
    for (const auto& match : matches) {
        oss << "- [" << match.type << "] " << match.path.string() << "\n";
    }
    result.text = oss.str();
    return result;
}

}  // namespace local_mcp::plugins::filesystem
