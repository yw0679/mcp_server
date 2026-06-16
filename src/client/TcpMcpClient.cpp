// 自定义 TCP MCP client 实现。
// 该文件负责拉起本地 Reactor TCP server 子进程，并通过自定义分帧协议
// 发送 JSON-RPC 请求、接收 JSON 响应。
#include "local_mcp/client/McpClient.h"

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <thread>
#include <utility>

#include "McpClientInternal.h"
#include "local_mcp/transport/TcpFraming.h"

using json = nlohmann::json;

namespace local_mcp {
namespace {

constexpr char kTcpHostEnv[] = "MCP_TCP_HOST";
constexpr char kTcpPortEnv[] = "MCP_TCP_PORT";

bool ConnectTcpSocket(const std::string& host,
                      int port,
                      int& socket_fd,
                      std::string& error_message) {
    socket_fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (socket_fd < 0) {
        error_message = std::string("Failed to create TCP socket: ") + std::strerror(errno);
        return false;
    }

    sockaddr_in address {};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<uint16_t>(port));
    if (::inet_pton(AF_INET, host.c_str(), &address.sin_addr) != 1) {
        error_message = "Invalid TCP host: " + host;
        detail::CloseFd(socket_fd);
        return false;
    }

    if (::connect(socket_fd,
                  reinterpret_cast<sockaddr*>(&address),
                  sizeof(address)) != 0) {
        error_message = std::string("Failed to connect TCP MCP server: ") +
            std::strerror(errno);
        detail::CloseFd(socket_fd);
        return false;
    }
    return true;
}

}  // namespace

TcpMcpClient::TcpMcpClient(std::string server_executable,
                           std::vector<std::string> server_arguments)
    : server_executable_(std::move(server_executable)),
      server_arguments_(std::move(server_arguments)) {}

TcpMcpClient::~TcpMcpClient() {
    Shutdown();
}

bool TcpMcpClient::Initialize(std::string& error_message) {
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

bool TcpMcpClient::ListTools(std::vector<ToolDefinition>& tools,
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

bool TcpMcpClient::CallTool(const std::string& name,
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

bool TcpMcpClient::EnsureStarted(std::string& error_message) {
    if (child_pid_ > 0) {
        return true;
    }

    port_ = detail::AllocatePort(error_message);
    if (port_ == 0) {
        return false;
    }

    child_pid_ = ::fork();
    if (child_pid_ < 0) {
        error_message = std::string("fork failed: ") + std::strerror(errno);
        return false;
    }

    if (child_pid_ == 0) {
        const std::string port_text = std::to_string(port_);
        detail::SilenceChildStderr();
        ::setenv(kTcpHostEnv, host_.c_str(), 1);
        ::setenv(kTcpPortEnv, port_text.c_str(), 1);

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

    for (int attempt = 0; attempt < detail::kStartupAttempts; ++attempt) {
        if (!detail::WaitForChildReady(child_pid_, error_message)) {
            detail::TerminateChild(child_pid_);
            return false;
        }

        int socket_fd = -1;
        if (ConnectTcpSocket(host_, port_, socket_fd, error_message)) {
            detail::CloseFd(socket_fd);
            return true;
        }
        std::this_thread::sleep_for(detail::kStartupPause);
    }

    error_message = "Timed out waiting for TCP MCP server to start.";
    detail::TerminateChild(child_pid_);
    return false;
}

bool TcpMcpClient::EnsureConnected(std::string& error_message) {
    if (!EnsureStarted(error_message)) {
        return false;
    }
    if (socket_fd_ >= 0) {
        return true;
    }
    return ConnectTcpSocket(host_, port_, socket_fd_, error_message);
}

bool TcpMcpClient::SendRequest(const json& request,
                               json& response,
                               std::string& error_message) {
    if (!EnsureConnected(error_message)) {
        return false;
    }

    std::string frame;
    if (!transport::BuildFrame(request.dump(), frame, error_message)) {
        return false;
    }
    if (!detail::WriteAll(socket_fd_, frame, error_message)) {
        detail::CloseFd(socket_fd_);
        read_buffer_.clear();
        return false;
    }

    if (!ReadResponseFrame(response, error_message)) {
        detail::CloseFd(socket_fd_);
        read_buffer_.clear();
        return false;
    }
    return true;
}

bool TcpMcpClient::ReadResponseFrame(json& response,
                                     std::string& error_message) {
    while (true) {
        std::string payload;
        bool has_frame = false;
        if (!transport::TryExtractFrame(
                read_buffer_, payload, has_frame, error_message)) {
            return false;
        }
        if (has_frame) {
            if (transport::IsHeartbeatPayload(payload)) {
                continue;
            }
            try {
                response = json::parse(payload);
                return true;
            } catch (const json::exception& e) {
                error_message = std::string("Invalid JSON returned by TCP MCP server: ") +
                    e.what();
                return false;
            }
        }

        char chunk[8192];
        const ssize_t bytes = ::recv(socket_fd_, chunk, sizeof(chunk), 0);
        if (bytes == 0) {
            error_message = "TCP MCP server closed the connection.";
            return false;
        }
        if (bytes < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                continue;
            }
            error_message = std::string("Failed to read TCP MCP response: ") +
                std::strerror(errno);
            return false;
        }
        read_buffer_.append(chunk, static_cast<size_t>(bytes));
    }
}

void TcpMcpClient::Shutdown() {
    detail::CloseFd(socket_fd_);
    read_buffer_.clear();
    detail::TerminateChild(child_pid_);
}

}  // namespace local_mcp
