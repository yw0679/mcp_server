// stdio 调试 CLI 入口。
// 该文件负责拉起本地 stdio MCP server，列出可用工具并支持手动发起 tools/call，
// 方便在不接入上位 AI 的情况下验证协议和设备工具行为。
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include <limits.h>
#include <unistd.h>

#include "local_mcp/client/McpClient.h"

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

struct CliOptions {
    local_mcp::McpServerLaunchOptions server_options;
    std::string config_path;
    std::string plugins_dir;
};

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

bool ParseCliOptions(int argc, char** argv, CliOptions& options) {
    options = CliOptions{};
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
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
        if (arg.rfind("config=", 0) == 0) {
            options.config_path = arg.substr(std::string("config=").size());
            continue;
        }
        if (arg.rfind("pluginsDir=", 0) == 0) {
            options.plugins_dir = arg.substr(std::string("pluginsDir=").size());
            continue;
        }

        std::cerr << "Unknown argument: " << arg << "\n";
        return false;
    }
    return true;
}

std::vector<fs::path> BuildExecutableCandidates(const fs::path& base_dir) {
    return {
        base_dir / "local_mcp_server_stdio",
        base_dir.parent_path() / "server_stdio" / "local_mcp_server_stdio"
    };
}

const fs::path* FindExecutable(const std::vector<fs::path>& candidates) {
    for (const auto& candidate : candidates) {
        if (fs::exists(candidate)) {
            return &candidate;
        }
    }
    return nullptr;
}

std::vector<std::string> BuildServerArguments(const CliOptions& options) {
    std::vector<std::string> arguments = {
        std::string("--add-test-tools=") +
            (options.server_options.add_test_tools ? "on" : "off")
    };
    if (!options.config_path.empty()) {
        arguments.push_back("--config=" + options.config_path);
    }
    if (!options.plugins_dir.empty()) {
        arguments.push_back("--plugins-dir=" + options.plugins_dir);
    }
    return arguments;
}

void PrintHelp() {
    std::cout
        << "Commands:\n"
        << "  help\n"
        << "  tools\n"
        << "  call <tool_name> <json_arguments>\n"
        << "  exit | quit\n";
}

bool StartsWith(const std::string& value, const std::string& prefix) {
    return value.rfind(prefix, 0) == 0;
}

}  // namespace

int main(int argc, char** argv) {
    CliOptions options;
    if (!ParseCliOptions(argc, argv, options)) {
        return 1;
    }

    const fs::path executable_dir = GetExecutableDir(argv[0]);
    const std::vector<fs::path> candidates = BuildExecutableCandidates(executable_dir);
    const fs::path* server_path = FindExecutable(candidates);
    if (server_path == nullptr) {
        std::cerr << "Cannot find stdio MCP server executable near: "
                  << executable_dir.string() << "\n";
        return 1;
    }

    std::string error_message;
    local_mcp::StdioMcpClient client(server_path->string(), BuildServerArguments(options));
    if (!client.Initialize(error_message)) {
        std::cerr << "Failed to initialize stdio MCP session: "
                  << error_message << "\n";
        return 1;
    }

    std::cout << "local_mcp stdio debug cli\n";
    std::cout << "Type 'help' to see available commands.\n";

    std::string line;
    while (true) {
        std::cout << "mcp> " << std::flush;
        if (!std::getline(std::cin, line)) {
            break;
        }

        if (line == "exit" || line == "quit") {
            break;
        }
        if (line == "help") {
            PrintHelp();
            continue;
        }
        if (line == "tools") {
            std::vector<local_mcp::ToolDefinition> tools;
            if (!client.ListTools(tools, error_message)) {
                std::cerr << error_message << "\n";
                continue;
            }
            for (const auto& tool : tools) {
                std::cout << "- " << tool.name;
                if (!tool.category.empty()) {
                    std::cout << " [" << tool.category << "]";
                }
                std::cout << "\n  " << tool.description << "\n";
            }
            continue;
        }
        if (StartsWith(line, "call ")) {
            const std::string payload = line.substr(5);
            const size_t first_space = payload.find(' ');
            if (first_space == std::string::npos) {
                std::cerr << "Usage: call <tool_name> <json_arguments>\n";
                continue;
            }

            const std::string tool_name = payload.substr(0, first_space);
            const std::string json_text = payload.substr(first_space + 1);
            json arguments;
            try {
                arguments = json::parse(json_text);
            } catch (const json::exception& e) {
                std::cerr << "Invalid JSON arguments: " << e.what() << "\n";
                continue;
            }
            if (!arguments.is_object()) {
                std::cerr << "Arguments must be a JSON object.\n";
                continue;
            }

            local_mcp::ToolCallResult result;
            if (!client.CallTool(tool_name, arguments, result, error_message)) {
                std::cerr << error_message << "\n";
                continue;
            }
            std::cout << result.text << "\n";
            continue;
        }

        std::cerr << "Unknown command. Type 'help' for usage.\n";
    }

    return 0;
}
