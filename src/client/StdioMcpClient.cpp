// stdio MCP client 实现。
// 该文件负责拉起本地 stdio MCP 服务子进程，通过 pipe 收发 JSON-RPC 文本，
// 让 CLI 可以在不经过 HTTP 的情况下直接调用 MCP 工具。
#include "local_mcp/client/McpClient.h"

#include <utility>

#include "McpClientInternal.h"

using json = nlohmann::json;

namespace local_mcp {

// 保存 stdio server 可执行文件路径，供首次请求时拉起子进程。
StdioMcpClient::StdioMcpClient(std::string server_executable,
                               std::vector<std::string> server_arguments)
    : server_executable_(std::move(server_executable)),
      server_arguments_(std::move(server_arguments)) {}

// 析构时关闭 pipe 和子进程，回收 stdio transport 资源。
StdioMcpClient::~StdioMcpClient() {
    Shutdown();
}

// 启动服务并发送 initialize 请求，完成 MCP 会话初始化。
bool StdioMcpClient::Initialize(std::string& error_message) {
    if (!EnsureStarted(error_message)) {
        return false;
    }

    json response;
    return SendRequest(
               {
                   {"jsonrpc", "2.0"},
                   {"id", next_request_id_++},
                   {"method", "initialize"}
               },
               response,
               error_message) &&
           !detail::ParseJsonRpcError(response, error_message);
}

// 获取服务端声明的工具列表并转换成统一结构。
bool StdioMcpClient::ListTools(std::vector<ToolDefinition>& tools,
                               std::string& error_message) {
    json response;
    if (!SendRequest(
            {
                {"jsonrpc", "2.0"},
                {"id", next_request_id_++},
                {"method", "tools/list"}
            },
            response,
            error_message)) {
        return false;
    }
    return detail::ParseToolDefinitions(response, tools, error_message);
}

// 发送 tools/call 请求到 stdio server，并解析工具执行结果。
bool StdioMcpClient::CallTool(const std::string& name,
                              const json& arguments,
                              ToolCallResult& result,
                              std::string& error_message) {
    json response;
    if (!SendRequest(
            {
                {"jsonrpc", "2.0"},
                {"id", next_request_id_++},
                {"method", "tools/call"},
                {"params", {
                    {"name", name},
                    {"arguments", arguments}
                }}
            },
            response,
            error_message)) {
        return false;
    }
    return detail::ParseToolResultObject(response, result, error_message);
}

// 确保 stdio server 子进程和双向 pipe 已准备好可供请求使用。
bool StdioMcpClient::EnsureStarted(std::string& error_message) {
    if (child_pid_ > 0) {
        return true;
    }

    int stdin_pipe[2];
    int stdout_pipe[2];
    if (::pipe(stdin_pipe) != 0 || ::pipe(stdout_pipe) != 0) {
        error_message = std::string("Failed to create pipes: ") + std::strerror(errno);
        return false;
    }

    child_pid_ = ::fork();
    if (child_pid_ < 0) {
        error_message = std::string("fork failed: ") + std::strerror(errno);
        detail::CloseFd(stdin_pipe[0]);
        detail::CloseFd(stdin_pipe[1]);
        detail::CloseFd(stdout_pipe[0]);
        detail::CloseFd(stdout_pipe[1]);
        return false;
    }

    if (child_pid_ == 0) {
        detail::SilenceChildStderr();
        ::dup2(stdin_pipe[0], STDIN_FILENO);
        ::dup2(stdout_pipe[1], STDOUT_FILENO);
        detail::CloseFd(stdin_pipe[0]);
        detail::CloseFd(stdin_pipe[1]);
        detail::CloseFd(stdout_pipe[0]);
        detail::CloseFd(stdout_pipe[1]);

        std::vector<char*> argv;
        argv.reserve(server_arguments_.size() + 2U);
        argv.push_back(const_cast<char*>(server_executable_.c_str()));
        for (auto& argument : server_arguments_) {
            argv.push_back(const_cast<char*>(argument.c_str()));
        }
        argv.push_back(nullptr);
        ::execv(server_executable_.c_str(), argv.data());
        _exit(127);
    }

    detail::CloseFd(stdin_pipe[0]);
    detail::CloseFd(stdout_pipe[1]);
    write_fd_ = stdin_pipe[1];
    read_fd_ = stdout_pipe[0];

    return detail::WaitForChildReady(child_pid_, error_message);
}

// 以“一行一个 JSON-RPC 报文”的方式通过 pipe 收发请求与响应。
bool StdioMcpClient::SendRequest(const json& request,
                                 json& response,
                                 std::string& error_message) {
    if (!EnsureStarted(error_message)) {
        return false;
    }

    const std::string serialized = request.dump() + "\n";
    if (!detail::WriteAll(write_fd_, serialized, error_message)) {
        return false;
    }

    std::string line;
    if (!detail::ReadLine(read_fd_, line, error_message)) {
        return false;
    }

    try {
        response = json::parse(line);
        return true;
    } catch (const json::exception& e) {
        error_message = std::string("Invalid JSON returned by MCP server: ") + e.what();
        return false;
    }
}

// 关闭 pipe 描述符并等待子进程退出，避免资源泄漏。
void StdioMcpClient::Shutdown() {
    detail::CloseFd(write_fd_);
    detail::CloseFd(read_fd_);
    if (child_pid_ > 0) {
        ::waitpid(child_pid_, nullptr, 0);
        child_pid_ = -1;
    }
}

}  // namespace local_mcp
