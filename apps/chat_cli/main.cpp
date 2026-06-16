// 交互式命令行入口。
// 该文件负责解析 transport 与测试工具开关、加载本地模型配置、
// 创建 MCP client，并把用户输入交给外部大模型路由器完成工具调用闭环。
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include <limits.h>
#include <unistd.h>

#include "local_mcp/agent/OpenAIModelRouter.h"
#include "local_mcp/client/McpClient.h"

namespace fs = std::filesystem;

namespace {

struct CliOptions {
    std::string transport = "stdio";
    local_mcp::McpServerLaunchOptions server_options;
    local_mcp::agent::OpenAIModelRouterOptions router_options;
};

// 定位当前可执行文件所在目录，便于后续查找本地配置和 server 可执行文件。
std::string GetExecutableDir(const char* argv0) {
    char buffer[PATH_MAX];
    const ssize_t size = ::readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
    if (size > 0) {
        buffer[size] = '\0';
        return fs::path(buffer).parent_path().string();
    }

    if (argv0 != nullptr && *argv0 != '\0') {
        const fs::path candidate = fs::absolute(argv0);
        if (candidate.has_parent_path()) {
            return candidate.parent_path().string();
        }
    }

    return fs::current_path().string();
}

// 去掉字符串首尾的空白字符，便于后续解析命令行和配置项。
std::string Trim(std::string value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return "";
    }
    const auto last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}

// 去掉包裹在配置值外层的单双引号。
std::string StripQuotes(std::string value) {
    value = Trim(value);
    if (value.size() >= 2 &&
        ((value.front() == '"' && value.back() == '"') ||
         (value.front() == '\'' && value.back() == '\''))) {
        return value.substr(1, value.size() - 2);
    }
    return value;
}

// 解析 CLI 选项，只保留 transport、RAG 和测试工具开关三个参数。
bool ParseCliOptions(int argc, char** argv, CliOptions& options) {
    options = CliOptions{};
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg.rfind("transport=", 0) == 0) {
            options.transport = arg.substr(std::string("transport=").size());
            continue;
        }
        if (arg.rfind("testTools=", 0) == 0) {
            const std::string value = arg.substr(std::string("testTools=").size());
            if (value == "on") {
                options.server_options.add_test_tools = true;
            } else if (value == "off") {
                options.server_options.add_test_tools = false;
            } else {
                std::cerr << "Unsupported testTools value: " << value << "\n";
                return false;
            }
            continue;
        }
        if (arg.rfind("RAG=", 0) == 0) {
            const std::string value = arg.substr(std::string("RAG=").size());
            if (value == "on") {
                options.router_options.enable_semantic_retrieval = true;
            } else if (value == "off") {
                options.router_options.enable_semantic_retrieval = false;
            } else {
                std::cerr << "Unsupported RAG value: " << value << "\n";
                return false;
            }
            continue;
        }

        std::cerr << "Unknown argument: " << arg << "\n";
        return false;
    }

    if (options.transport != "stdio" &&
        options.transport != "http" &&
        options.transport != "tcp") {
        std::cerr << "Unsupported transport: " << options.transport << "\n";
        return false;
    }
    return true;
}

// 按行加载 .env 风格文件，把键值对写入当前进程环境变量。
void LoadEnvFile(const fs::path& path) {
    std::ifstream input(path);
    if (!input.is_open()) {
        return;
    }

    std::string line;
    while (std::getline(input, line)) {
        const std::string trimmed = Trim(line);
        if (trimmed.empty() || trimmed[0] == '#') {
            continue;
        }

        const auto equal = trimmed.find('=');
        if (equal == std::string::npos) {
            continue;
        }

        const std::string key = Trim(trimmed.substr(0, equal));
        const std::string value = StripQuotes(trimmed.substr(equal + 1));
        if (!key.empty()) {
            ::setenv(key.c_str(), value.c_str(), 0);
        }
    }
}

// 从当前目录和可执行文件附近逐级查找 .env.local 并依次加载。
void LoadLocalEnvFiles(const std::string& executable_dir) {
    std::vector<fs::path> candidates;
    candidates.push_back(fs::current_path() / ".env.local");

    fs::path cursor = executable_dir;
    for (int depth = 0; depth < 5 && !cursor.empty(); ++depth) {
        candidates.push_back(cursor / ".env.local");
        if (!cursor.has_parent_path()) {
            break;
        }
        cursor = cursor.parent_path();
    }

    for (const auto& candidate : candidates) {
        if (fs::exists(candidate)) {
            LoadEnvFile(candidate);
        }
    }
}

}  // namespace

// 初始化本地 MCP client 与外部大模型路由器，并驱动交互式命令行会话。
int main(int argc, char** argv) {
    CliOptions options;
    if (!ParseCliOptions(argc, argv, options)) {
        return 1;
    }

    const std::string executable_dir = GetExecutableDir(argv[0]);
    LoadLocalEnvFiles(executable_dir);

    std::string error_message;
    local_mcp::agent::OpenAIModelConfig llm_config;
    if (!local_mcp::agent::OpenAIModelRouter::LoadConfigFromEnvironment(
            llm_config,
            error_message)) {
        std::cerr << "Failed to load OpenAI-compatible model config: "
                  << error_message << "\n";
        return 1;
    }

    auto client = local_mcp::CreateMcpClient(
        options.transport,
        executable_dir,
        options.server_options,
        error_message);
    if (!client) {
        std::cerr << error_message << "\n";
        return 1;
    }

    if (!client->Initialize(error_message)) {
        std::cerr << "Failed to initialize MCP session: " << error_message << "\n";
        return 1;
    }

    std::vector<local_mcp::ToolDefinition> tools;
    if (!client->ListTools(tools, error_message)) {
        std::cerr << "Failed to fetch tool list: " << error_message << "\n";
        return 1;
    }

    local_mcp::agent::OpenAIModelRouter openai_router(
        llm_config,
        options.router_options);
    openai_router.SetAvailableTools(tools);

    std::cout << "local_mcp chat started with transport=" << options.transport << "\n";
    std::cout << "Type 'exit' or 'quit' to leave.\n";

    std::string line;
    while (true) {
        std::cout << "> " << std::flush;
        if (!std::getline(std::cin, line)) {
            break;
        }

        if (line == "exit" || line == "quit") {
            break;
        }

        const local_mcp::agent::ChatTurnResult turn_result =
            openai_router.HandleUserPrompt(
                line,
                *client,
                [](const std::string& trace_line) {
                    std::cout << trace_line << "\n";
                });
        std::cout << turn_result.text << "\n";
        std::cout << "total_tokens=";
        if (turn_result.total_tokens.has_value()) {
            std::cout << *turn_result.total_tokens << "\n";
        } else {
            std::cout << "unavailable\n";
        }
    }

    return 0;
}
