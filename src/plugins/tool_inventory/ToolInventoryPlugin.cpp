// 工具盘点插件实现。
// 该文件负责通过当前 server 可执行文件的命令行导出模式读取工具清单，
// 并把总数与可选的工具名称列表以文本结果形式返回给模型。
#include "local_mcp/plugins/tool_inventory/ToolInventoryPlugin.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

#include <limits.h>
#include <sys/wait.h>
#include <unistd.h>

using json = nlohmann::json;

namespace local_mcp::plugins::tool_inventory {
namespace {

constexpr char kDumpToolsFlag[] = "--dump-tools-json";
constexpr char kAddTestToolsEnv[] = "LOCAL_MCP_SERVER_ADD_TEST_TOOLS";
constexpr int kDefaultListLimit = 50;
constexpr int kMaxListLimit = 500;

// 构造简单对象类型 schema，复用于工具参数定义。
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

// 读取当前进程对应的 server 可执行文件路径。
bool ResolveCurrentExecutable(std::string& executable_path,
                              std::string& error_message) {
    char buffer[PATH_MAX];
    const ssize_t size = ::readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
    if (size <= 0) {
        error_message = "无法解析当前 server 可执行文件路径。";
        return false;
    }

    buffer[size] = '\0';
    executable_path = buffer;
    return true;
}

// 读取管道中的全部文本输出。
bool ReadAllFromFd(int fd,
                   std::string& output,
                   std::string& error_message) {
    output.clear();

    char buffer[4096];
    while (true) {
        const ssize_t bytes = ::read(fd, buffer, sizeof(buffer));
        if (bytes == 0) {
            return true;
        }
        if (bytes < 0) {
            if (errno == EINTR) {
                continue;
            }
            error_message = "读取工具盘点子进程输出失败。";
            return false;
        }

        output.append(buffer, static_cast<size_t>(bytes));
    }
}

// 派生一个 helper 子进程，执行 server 的工具导出模式并抓取输出。
bool RunInventoryHelper(const std::string& executable_path,
                        const std::string& add_test_tools_argument,
                        std::string& output,
                        std::string& error_message) {
    output.clear();

    int output_pipe[2];
    if (::pipe(output_pipe) != 0) {
        error_message = "创建工具盘点输出管道失败。";
        return false;
    }

    const pid_t child_pid = ::fork();
    if (child_pid < 0) {
        error_message = "创建工具盘点子进程失败。";
        ::close(output_pipe[0]);
        ::close(output_pipe[1]);
        return false;
    }

    if (child_pid == 0) {
        ::dup2(output_pipe[1], STDOUT_FILENO);
        ::dup2(output_pipe[1], STDERR_FILENO);
        ::close(output_pipe[0]);
        ::close(output_pipe[1]);

        std::vector<std::string> arguments = {
            executable_path,
            kDumpToolsFlag,
            add_test_tools_argument
        };
        std::vector<char*> argv;
        argv.reserve(arguments.size() + 1U);
        for (auto& argument : arguments) {
            argv.push_back(const_cast<char*>(argument.c_str()));
        }
        argv.push_back(nullptr);

        ::execv(executable_path.c_str(), argv.data());
        _exit(127);
    }

    ::close(output_pipe[1]);

    if (!ReadAllFromFd(output_pipe[0], output, error_message)) {
        ::close(output_pipe[0]);
        ::waitpid(child_pid, nullptr, 0);
        return false;
    }
    ::close(output_pipe[0]);

    int status = 0;
    if (::waitpid(child_pid, &status, 0) < 0) {
        error_message = "等待工具盘点子进程结束失败。";
        return false;
    }

    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        error_message = output.empty()
            ? "工具盘点子进程执行失败。"
            : "工具盘点子进程执行失败:\n" + output;
        return false;
    }

    return true;
}

// 从环境变量恢复当前 server 的测试工具开关，保证 helper 看到同一套工具。
std::string BuildAddTestToolsArgument() {
    const char* value = std::getenv(kAddTestToolsEnv);
    const std::string normalized = value == nullptr ? "off" : value;
    return std::string("--add-test-tools=") +
        (normalized == "on" ? "on" : "off");
}

// 解析 include_names 选项，默认只返回工具总数以节省 token。
bool ParseIncludeNames(const json& arguments,
                       bool& include_names,
                       ToolCallResult& result) {
    include_names = false;
    if (!arguments.contains("include_names")) {
        return true;
    }
    if (!arguments["include_names"].is_boolean()) {
        result.is_error = true;
        result.text = "参数错误: include_names 必须是布尔值。";
        return false;
    }
    include_names = arguments["include_names"].get<bool>();
    return true;
}

// 解析名称输出上限，避免一次性把超长工具列表塞回模型上下文。
bool ParseListLimit(const json& arguments,
                    int& limit,
                    ToolCallResult& result) {
    limit = kDefaultListLimit;
    if (!arguments.contains("limit")) {
        return true;
    }
    if (!arguments["limit"].is_number_integer()) {
        result.is_error = true;
        result.text = "参数错误: limit 必须是整数。";
        return false;
    }

    limit = arguments["limit"].get<int>();
    if (limit <= 0 || limit > kMaxListLimit) {
        result.is_error = true;
        result.text = "参数错误: limit 必须在 1 到 500 之间。";
        return false;
    }
    return true;
}

// 把 helper 导出的 JSON 转成更适合模型消费的简洁文本。
ToolCallResult BuildInventoryResultText(const json& inventory,
                                        bool include_names,
                                        int limit) {
    ToolCallResult result;

    if (!inventory.is_object() ||
        !inventory.contains("tool_count") ||
        !inventory["tool_count"].is_number_unsigned() ||
        !inventory.contains("tools") ||
        !inventory["tools"].is_array()) {
        result.is_error = true;
        result.text = "工具盘点输出格式无效。";
        return result;
    }

    const auto& tools = inventory["tools"];
    std::ostringstream oss;
    oss << "当前共加载 " << inventory["tool_count"].get<size_t>() << " 个工具。";

    if (include_names) {
        const int total_tools = static_cast<int>(tools.size());
        const int listed = std::min(limit, total_tools);
        if (listed > 0) {
            oss << "\n工具名称:";
            for (int i = 0; i < listed; ++i) {
                const auto& tool = tools[static_cast<size_t>(i)];
                if (tool.is_object() && tool.contains("name") && tool["name"].is_string()) {
                    oss << "\n- " << tool["name"].get<std::string>();
                }
            }
        }
        if (listed < total_tools) {
            oss << "\n其余 " << (total_tools - listed)
                << " 个工具已省略，可调大 limit 继续查看。";
        }
    }

    result.text = oss.str();
    return result;
}

// 运行工具盘点 helper 并把 JSON 输出解析出来。
ToolCallResult RunGetToolInventory(const json& arguments) {
    ToolCallResult result;

    bool include_names = false;
    int limit = kDefaultListLimit;
    if (!ParseIncludeNames(arguments, include_names, result) ||
        !ParseListLimit(arguments, limit, result)) {
        return result;
    }

    std::string executable_path;
    std::string error_message;
    if (!ResolveCurrentExecutable(executable_path, error_message)) {
        result.is_error = true;
        result.text = error_message;
        return result;
    }

    std::string output;
    if (!RunInventoryHelper(executable_path,
                            BuildAddTestToolsArgument(),
                            output,
                            error_message)) {
        result.is_error = true;
        result.text = error_message;
        return result;
    }

    try {
        return BuildInventoryResultText(json::parse(output), include_names, limit);
    } catch (const json::exception& e) {
        result.is_error = true;
        result.text = std::string("解析工具盘点结果失败: ") + e.what();
        return result;
    }
}

}  // namespace

// 返回工具盘点插件对外暴露的全部工具定义。
std::vector<ToolDefinition> ToolInventoryPlugin::ListTools() const {
    return {
        {
            "get_tool_inventory",
            "返回当前 MCP Server 已加载的工具总数，并可按需列出工具名称。",
            BuildObjectSchema(
                {
                    {"include_names", {
                        {"type", "boolean"},
                        {"description", "是否在总数之外附带返回工具名称列表，默认 false"}
                    }},
                    {"limit", {
                        {"type", "integer"},
                        {"description", "当 include_names=true 时，最多返回多少个工具名，默认 50，上限 500"}
                    }}
                }),
            "operations",
            {"inventory", "tools", "diagnostics"}
        }
    };
}

// 按工具名分发到工具盘点逻辑。
bool ToolInventoryPlugin::CallTool(const std::string& name,
                                   const nlohmann::json& arguments,
                                   ToolCallResult& result) const {
    if (name == "get_tool_inventory") {
        result = RunGetToolInventory(arguments);
        return true;
    }
    return false;
}

}  // namespace local_mcp::plugins::tool_inventory
