// MCP client 内部共享工具。
// 该头文件只供 client 实现内部复用，集中封装 pipe 读写、JSON-RPC 解析、
// 子进程生命周期管理和端口分配等底层细节，避免两个 transport 重复实现。
#ifndef LOCAL_MCP_CLIENT_MCP_CLIENT_INTERNAL_H
#define LOCAL_MCP_CLIENT_MCP_CLIENT_INTERNAL_H

#include <chrono>
#include <csignal>
#include <cstring>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "nlohmann/json.hpp"
#include "local_mcp/client/McpClient.h"

namespace local_mcp::detail {

constexpr int kStartupAttempts = 50;
constexpr std::chrono::milliseconds kStartupPause(100);

// 把完整字符串写入指定文件描述符，避免短写导致报文不完整。
inline bool WriteAll(int fd, const std::string& data, std::string& error_message) {
    size_t offset = 0;
    while (offset < data.size()) {
        const ssize_t written = ::write(fd, data.data() + offset, data.size() - offset);
        if (written < 0) {
            error_message = std::string("Write failed: ") + std::strerror(errno);
            return false;
        }
        offset += static_cast<size_t>(written);
    }
    return true;
}

// 从文件描述符读取一行文本，作为单条 JSON-RPC 响应报文。
inline bool ReadLine(int fd, std::string& line, std::string& error_message) {
    line.clear();
    char ch = '\0';
    while (true) {
        const ssize_t read_size = ::read(fd, &ch, 1);
        if (read_size == 0) {
            error_message = "MCP server closed the connection.";
            return false;
        }
        if (read_size < 0) {
            if (errno == EINTR) {
                continue;
            }
            error_message = std::string("Read failed: ") + std::strerror(errno);
            return false;
        }
        if (ch == '\n') {
            return true;
        }
        line.push_back(ch);
    }
}

// 从 JSON-RPC 响应中提取 error.message，统一成可读错误字符串。
inline bool ParseJsonRpcError(const nlohmann::json& response,
                              std::string& error_message) {
    if (!response.contains("error")) {
        return false;
    }

    const auto& error = response["error"];
    if (error.is_object() &&
        error.contains("message") &&
        error["message"].is_string()) {
        error_message = error["message"].get<std::string>();
    } else {
        error_message = "Unknown JSON-RPC error.";
    }
    return true;
}

// 校验 tools/call 返回结构，并抽取文本结果与错误标志。
inline bool ParseToolResultObject(const nlohmann::json& response,
                                  ToolCallResult& result,
                                  std::string& error_message) {
    if (ParseJsonRpcError(response, error_message)) {
        return false;
    }
    if (!response.contains("result") || !response["result"].is_object()) {
        error_message = "Invalid tools/call response.";
        return false;
    }

    const auto& object = response["result"];
    result.is_error = object.value("isError", false);
    if (!object.contains("content") || !object["content"].is_array() ||
        object["content"].empty() || !object["content"][0].is_object() ||
        !object["content"][0].contains("text") ||
        !object["content"][0]["text"].is_string()) {
        error_message = "Invalid tool result payload.";
        return false;
    }

    result.text = object["content"][0]["text"].get<std::string>();
    return true;
}

// 校验 tools/list 返回结构，并转换成 ToolDefinition 数组。
inline bool ParseToolDefinitions(const nlohmann::json& response,
                                 std::vector<ToolDefinition>& tools,
                                 std::string& error_message) {
    if (ParseJsonRpcError(response, error_message)) {
        return false;
    }
    if (!response.contains("result") || !response["result"].is_object() ||
        !response["result"].contains("tools") ||
        !response["result"]["tools"].is_array()) {
        error_message = "Invalid tools/list response.";
        return false;
    }

    tools.clear();
    for (const auto& tool : response["result"]["tools"]) {
        if (!tool.is_object() || !tool.contains("name") || !tool["name"].is_string()) {
            error_message = "Invalid tool definition returned by server.";
            return false;
        }

        ToolDefinition definition;
        definition.name = tool["name"].get<std::string>();
        definition.description = tool.value("description", "");
        definition.input_schema = tool.value("inputSchema", nlohmann::json::object());
        tools.push_back(std::move(definition));
    }

    return true;
}

// 临时绑定回环地址上的随机端口，用于为本地 HTTP server 分配监听端口。
inline int AllocatePort(std::string& error_message) {
    const int sock = ::socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        error_message = std::string("Failed to create socket: ") + std::strerror(errno);
        return 0;
    }

    sockaddr_in address {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;

    if (::bind(sock, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
        error_message = std::string("Failed to bind socket: ") + std::strerror(errno);
        ::close(sock);
        return 0;
    }

    socklen_t length = sizeof(address);
    if (::getsockname(sock, reinterpret_cast<sockaddr*>(&address), &length) != 0) {
        error_message = std::string("Failed to inspect socket: ") + std::strerror(errno);
        ::close(sock);
        return 0;
    }

    const int port = ntohs(address.sin_port);
    ::close(sock);
    return port;
}

// 非阻塞探测子进程是否提前退出，用于启动阶段健康检查。
inline bool WaitForChildReady(int child_pid, std::string& error_message) {
    int status = 0;
    const pid_t result = ::waitpid(child_pid, &status, WNOHANG);
    if (result == 0) {
        return true;
    }
    if (result == child_pid) {
        std::ostringstream oss;
        oss << "Server process exited early";
        if (WIFEXITED(status)) {
            oss << " with code " << WEXITSTATUS(status);
        } else if (WIFSIGNALED(status)) {
            oss << " after signal " << WTERMSIG(status);
        }
        oss << ".";
        error_message = oss.str();
        return false;
    }

    error_message = std::string("waitpid failed: ") + std::strerror(errno);
    return false;
}

// 安全关闭文件描述符，并把句柄重置为无效值。
inline void CloseFd(int& fd) {
    if (fd >= 0) {
        ::close(fd);
        fd = -1;
    }
}

// 先尝试优雅终止子进程，超时后再强制杀掉。
inline void TerminateChild(int& child_pid) {
    if (child_pid <= 0) {
        return;
    }

    ::kill(child_pid, SIGTERM);
    for (int attempt = 0; attempt < 10; ++attempt) {
        const pid_t result = ::waitpid(child_pid, nullptr, WNOHANG);
        if (result == child_pid) {
            child_pid = -1;
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }

    ::kill(child_pid, SIGKILL);
    ::waitpid(child_pid, nullptr, 0);
    child_pid = -1;
}

// 在子进程中把 stderr 重定向到 /dev/null，避免污染协议输出。
inline void SilenceChildStderr() {
    const int devnull = ::open("/dev/null", O_WRONLY);
    if (devnull < 0) {
        return;
    }
    ::dup2(devnull, STDERR_FILENO);
    ::close(devnull);
}

}  // namespace local_mcp::detail

#endif
