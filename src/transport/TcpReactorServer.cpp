// 手写 epoll Reactor TCP server 实现。
// 该文件负责使用主从 Reactor + 非阻塞 ET I/O 承载自定义 MCP TCP 传输，
// 处理连接接入、分帧收发、心跳检测与 JSON-RPC 请求分发。
#include "local_mcp/transport/TcpReactorServer.h"

#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "local_mcp/transport/TcpFraming.h"

using json = nlohmann::json;

namespace local_mcp::transport {
namespace {

constexpr char kDefaultTcpHost[] = "127.0.0.1";
constexpr int kDefaultTcpPort = 4000;
constexpr int kListenBacklog = 128;
constexpr int kEpollWaitTimeoutMs = 1000;
constexpr size_t kEventBatchSize = 64U;
constexpr char kTcpHostEnv[] = "MCP_TCP_HOST";
constexpr char kTcpPortEnv[] = "MCP_TCP_PORT";
constexpr char kReactorThreadsEnv[] = "MCP_REACTOR_THREADS";
constexpr char kHeartbeatIntervalEnv[] = "MCP_HEARTBEAT_INTERVAL_SEC";
constexpr char kHeartbeatTimeoutEnv[] = "MCP_HEARTBEAT_TIMEOUT_SEC";

bool ParsePositiveIntEnv(const char* env_name,
                         int default_value,
                         int& value,
                         std::string& error_message) {
    const char* env = ::getenv(env_name);
    if (env == nullptr || *env == '\0') {
        value = default_value;
        return true;
    }

    char* end = nullptr;
    const long parsed = std::strtol(env, &end, 10);
    if (end == env || *end != '\0' || parsed <= 0 ||
        parsed > std::numeric_limits<int>::max()) {
        error_message =
            std::string("Invalid value for ") + env_name + ": " + env;
        return false;
    }

    value = static_cast<int>(parsed);
    return true;
}

size_t ResolveDefaultReactorThreads() {
    const unsigned int hardware_threads = std::thread::hardware_concurrency();
    if (hardware_threads == 0U) {
        return 1U;
    }
    return static_cast<size_t>(hardware_threads);
}

bool SetNonBlocking(int fd, std::string& error_message) {
    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags < 0) {
        error_message = std::string("fcntl(F_GETFL) failed: ") + std::strerror(errno);
        return false;
    }
    if (::fcntl(fd, F_SETFL, flags | O_NONBLOCK) != 0) {
        error_message = std::string("fcntl(F_SETFL) failed: ") + std::strerror(errno);
        return false;
    }
    return true;
}

void CloseFd(int& fd) {
    if (fd >= 0) {
        ::close(fd);
        fd = -1;
    }
}

bool AddEpollFd(int epoll_fd,
                int fd,
                uint32_t events,
                void* ptr,
                std::string& error_message) {
    epoll_event event {};
    event.events = events;
    event.data.ptr = ptr;
    if (::epoll_ctl(epoll_fd, EPOLL_CTL_ADD, fd, &event) != 0) {
        error_message = std::string("epoll_ctl add failed: ") + std::strerror(errno);
        return false;
    }
    return true;
}

bool ModifyEpollFd(int epoll_fd,
                   int fd,
                   uint32_t events,
                   void* ptr,
                   std::string& error_message) {
    epoll_event event {};
    event.events = events;
    event.data.ptr = ptr;
    if (::epoll_ctl(epoll_fd, EPOLL_CTL_MOD, fd, &event) != 0) {
        error_message = std::string("epoll_ctl mod failed: ") + std::strerror(errno);
        return false;
    }
    return true;
}

void RemoveEpollFd(int epoll_fd, int fd) {
    ::epoll_ctl(epoll_fd, EPOLL_CTL_DEL, fd, nullptr);
}

bool BuildJsonResponseFrame(const json& response,
                            std::string& frame,
                            std::string& error_message) {
    return BuildFrame(response.dump(), frame, error_message);
}

struct Connection {
    explicit Connection(int connection_fd)
        : fd(connection_fd) {}

    int fd = -1;
    uint32_t subscribed_events = EPOLLIN | EPOLLET | EPOLLRDHUP;
    std::string read_buffer;
    std::deque<std::string> write_queue;
    size_t write_offset = 0U;
    std::chrono::steady_clock::time_point last_active_at =
        std::chrono::steady_clock::now();
    std::chrono::steady_clock::time_point last_heartbeat_sent_at =
        std::chrono::steady_clock::time_point::min();
};

class SubReactor {
public:
    SubReactor(const mcp::McpRequestHandler& handler,
               const TcpServerConfig& config)
        : handler_(handler),
          config_(config) {}

    ~SubReactor() {
        Stop();
    }

    bool Start(std::string& error_message) {
        epoll_fd_ = ::epoll_create1(0);
        if (epoll_fd_ < 0) {
            error_message = std::string("epoll_create1 failed: ") + std::strerror(errno);
            return false;
        }

        wake_fd_ = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        if (wake_fd_ < 0) {
            error_message = std::string("eventfd failed: ") + std::strerror(errno);
            return false;
        }

        if (!AddEpollFd(epoll_fd_,
                        wake_fd_,
                        EPOLLIN | EPOLLET,
                        nullptr,
                        error_message)) {
            return false;
        }

        thread_ = std::thread([this]() { RunLoop(); });
        return true;
    }

    void Stop() {
        running_.store(false);
        Wake();
        if (thread_.joinable()) {
            thread_.join();
        }

        for (auto& entry : connections_) {
            CloseFd(entry.second->fd);
        }
        connections_.clear();
        CloseFd(wake_fd_);
        CloseFd(epoll_fd_);
    }

    bool EnqueueAcceptedFd(int fd, std::string& error_message) {
        {
            std::lock_guard<std::mutex> lock(queue_mutex_);
            pending_connections_.push_back(fd);
        }

        if (!Wake()) {
            error_message = "Failed to wake sub reactor.";
            return false;
        }
        return true;
    }

private:
    bool Wake() {
        if (wake_fd_ < 0) {
            return false;
        }
        const uint64_t value = 1;
        const ssize_t written = ::write(wake_fd_, &value, sizeof(value));
        return written == static_cast<ssize_t>(sizeof(value)) ||
               (written < 0 && errno == EAGAIN);
    }

    void RunLoop() {
        std::vector<epoll_event> events(kEventBatchSize);
        while (running_.load()) {
            const int ready =
                ::epoll_wait(epoll_fd_, events.data(), events.size(), kEpollWaitTimeoutMs);
            if (ready < 0) {
                if (errno == EINTR) {
                    continue;
                }
                std::cerr << "Sub reactor epoll_wait failed: "
                          << std::strerror(errno) << "\n";
                continue;
            }

            for (int i = 0; i < ready; ++i) {
                epoll_event& event = events[static_cast<size_t>(i)];
                if (event.data.ptr == nullptr) {
                    DrainWakeFd();
                    AttachPendingConnections();
                    continue;
                }

                auto* connection = static_cast<Connection*>(event.data.ptr);
                if (event.events & (EPOLLERR | EPOLLHUP | EPOLLRDHUP)) {
                    CloseConnection(connection->fd);
                    continue;
                }
                if ((event.events & EPOLLIN) && !HandleRead(*connection)) {
                    CloseConnection(connection->fd);
                    continue;
                }
                if ((event.events & EPOLLOUT) && !HandleWrite(*connection)) {
                    CloseConnection(connection->fd);
                }
            }

            AttachPendingConnections();
            ScanConnections();
        }
    }

    void DrainWakeFd() {
        uint64_t value = 0;
        while (::read(wake_fd_, &value, sizeof(value)) > 0) {
        }
    }

    void AttachPendingConnections() {
        std::vector<int> accepted_fds;
        {
            std::lock_guard<std::mutex> lock(queue_mutex_);
            accepted_fds.swap(pending_connections_);
        }

        for (int fd : accepted_fds) {
            auto connection = std::make_unique<Connection>(fd);
            std::string error_message;
            auto [it, inserted] = connections_.emplace(fd, std::move(connection));
            if (!inserted ||
                !AddEpollFd(epoll_fd_,
                            fd,
                            it->second->subscribed_events,
                            it->second.get(),
                            error_message)) {
                std::cerr << "Failed to attach accepted connection: "
                          << error_message << "\n";
                CloseFd(fd);
                if (inserted) {
                    connections_.erase(it);
                }
            }
        }
    }

    bool HandleRead(Connection& connection) {
        char buffer[8192];
        while (true) {
            const ssize_t bytes = ::recv(connection.fd, buffer, sizeof(buffer), 0);
            if (bytes == 0) {
                return false;
            }
            if (bytes < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    break;
                }
                if (errno == EINTR) {
                    continue;
                }
                return false;
            }

            connection.last_active_at = std::chrono::steady_clock::now();
            connection.read_buffer.append(buffer, static_cast<size_t>(bytes));
        }

        while (true) {
            std::string payload;
            bool has_frame = false;
            std::string error_message;
            if (!TryExtractFrame(connection.read_buffer,
                                 payload,
                                 has_frame,
                                 error_message)) {
                std::cerr << "Invalid TCP frame received: "
                          << error_message << "\n";
                return false;
            }
            if (!has_frame) {
                break;
            }

            connection.last_active_at = std::chrono::steady_clock::now();
            if (IsHeartbeatPayload(payload)) {
                continue;
            }

            const auto result = handler_.HandleText(payload);
            if (!result.has_response) {
                continue;
            }

            std::string response_frame;
            if (!BuildJsonResponseFrame(result.response, response_frame, error_message)) {
                std::cerr << "Failed to build response frame: "
                          << error_message << "\n";
                return false;
            }
            connection.write_queue.push_back(std::move(response_frame));
            if (!UpdateWriteInterest(connection, true)) {
                return false;
            }
            if (!HandleWrite(connection)) {
                return false;
            }
        }

        return true;
    }

    bool HandleWrite(Connection& connection) {
        while (!connection.write_queue.empty()) {
            std::string& frame = connection.write_queue.front();
            const char* data = frame.data() + connection.write_offset;
            const size_t remaining = frame.size() - connection.write_offset;
            const ssize_t bytes =
                ::send(connection.fd, data, remaining, MSG_NOSIGNAL);
            if (bytes < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    return UpdateWriteInterest(connection, true);
                }
                if (errno == EINTR) {
                    continue;
                }
                return false;
            }
            if (bytes == 0) {
                return false;
            }

            connection.write_offset += static_cast<size_t>(bytes);
            if (connection.write_offset == frame.size()) {
                connection.write_queue.pop_front();
                connection.write_offset = 0U;
            }
        }

        return UpdateWriteInterest(connection, false);
    }

    bool UpdateWriteInterest(Connection& connection, bool enable_write) {
        const uint32_t desired_events =
            EPOLLIN | EPOLLET | EPOLLRDHUP | (enable_write ? EPOLLOUT : 0U);
        if (connection.subscribed_events == desired_events) {
            return true;
        }

        std::string error_message;
        if (!ModifyEpollFd(epoll_fd_,
                           connection.fd,
                           desired_events,
                           &connection,
                           error_message)) {
            std::cerr << "Failed to update connection epoll events: "
                      << error_message << "\n";
            return false;
        }

        connection.subscribed_events = desired_events;
        return true;
    }

    void ScanConnections() {
        const auto now = std::chrono::steady_clock::now();
        std::vector<int> expired_fds;
        expired_fds.reserve(connections_.size());

        for (auto& entry : connections_) {
            Connection& connection = *entry.second;
            if (now - connection.last_active_at >= config_.heartbeat_timeout) {
                expired_fds.push_back(connection.fd);
                continue;
            }
            if (now - connection.last_active_at >= config_.heartbeat_interval &&
                now - connection.last_heartbeat_sent_at >= config_.heartbeat_interval) {
                std::string frame;
                std::string error_message;
                if (!BuildFrame(BuildHeartbeatPayload(), frame, error_message)) {
                    std::cerr << "Failed to build heartbeat frame: "
                              << error_message << "\n";
                    expired_fds.push_back(connection.fd);
                    continue;
                }
                connection.last_heartbeat_sent_at = now;
                connection.write_queue.push_back(std::move(frame));
                if (!UpdateWriteInterest(connection, true) ||
                    !HandleWrite(connection)) {
                    expired_fds.push_back(connection.fd);
                }
            }
        }

        for (int fd : expired_fds) {
            CloseConnection(fd);
        }
    }

    void CloseConnection(int fd) {
        auto it = connections_.find(fd);
        if (it == connections_.end()) {
            return;
        }
        RemoveEpollFd(epoll_fd_, fd);
        CloseFd(it->second->fd);
        connections_.erase(it);
    }

    const mcp::McpRequestHandler& handler_;
    TcpServerConfig config_;
    int epoll_fd_ = -1;
    int wake_fd_ = -1;
    std::unordered_map<int, std::unique_ptr<Connection>> connections_;
    std::mutex queue_mutex_;
    std::vector<int> pending_connections_;
    std::thread thread_;
    std::atomic<bool> running_ {true};
};

bool CreateListeningSocket(const TcpServerConfig& config,
                           int& listen_fd,
                           std::string& error_message) {
    listen_fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd < 0) {
        error_message = std::string("socket failed: ") + std::strerror(errno);
        return false;
    }

    int reuse = 1;
    ::setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

    if (!SetNonBlocking(listen_fd, error_message)) {
        CloseFd(listen_fd);
        return false;
    }

    sockaddr_in address {};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<uint16_t>(config.port));
    if (::inet_pton(AF_INET, config.host.c_str(), &address.sin_addr) != 1) {
        error_message = "Invalid MCP_TCP_HOST address: " + config.host;
        CloseFd(listen_fd);
        return false;
    }

    if (::bind(listen_fd,
               reinterpret_cast<sockaddr*>(&address),
               sizeof(address)) != 0) {
        error_message = std::string("bind failed: ") + std::strerror(errno);
        CloseFd(listen_fd);
        return false;
    }

    if (::listen(listen_fd, kListenBacklog) != 0) {
        error_message = std::string("listen failed: ") + std::strerror(errno);
        CloseFd(listen_fd);
        return false;
    }

    return true;
}

}  // namespace

bool LoadTcpServerConfigFromEnvironment(TcpServerConfig& config,
                                        std::string& error_message) {
    config = TcpServerConfig{};
    config.host = kDefaultTcpHost;
    config.port = kDefaultTcpPort;
    config.reactor_threads = ResolveDefaultReactorThreads();

    const char* host = ::getenv(kTcpHostEnv);
    if (host != nullptr && *host != '\0') {
        config.host = host;
    }

    int parsed_value = 0;
    if (!ParsePositiveIntEnv(kTcpPortEnv, kDefaultTcpPort, parsed_value, error_message)) {
        return false;
    }
    config.port = parsed_value;

    const int default_threads = static_cast<int>(config.reactor_threads);
    if (!ParsePositiveIntEnv(kReactorThreadsEnv,
                             default_threads,
                             parsed_value,
                             error_message)) {
        return false;
    }
    config.reactor_threads = static_cast<size_t>(parsed_value);

    if (!ParsePositiveIntEnv(kHeartbeatIntervalEnv, 5, parsed_value, error_message)) {
        return false;
    }
    config.heartbeat_interval = std::chrono::seconds(parsed_value);

    if (!ParsePositiveIntEnv(kHeartbeatTimeoutEnv, 15, parsed_value, error_message)) {
        return false;
    }
    config.heartbeat_timeout = std::chrono::seconds(parsed_value);
    if (config.heartbeat_timeout < config.heartbeat_interval) {
        error_message =
            "MCP_HEARTBEAT_TIMEOUT_SEC must be greater than or equal to interval.";
        return false;
    }

    return true;
}

TcpReactorServer::TcpReactorServer(const mcp::McpRequestHandler& handler,
                                   TcpServerConfig config)
    : handler_(handler),
      config_(std::move(config)) {}

bool TcpReactorServer::Run(std::string& error_message) {
    int listen_fd = -1;
    if (!CreateListeningSocket(config_, listen_fd, error_message)) {
        return false;
    }

    const int accept_epoll_fd = ::epoll_create1(0);
    if (accept_epoll_fd < 0) {
        error_message = std::string("epoll_create1 failed: ") + std::strerror(errno);
        CloseFd(listen_fd);
        return false;
    }

    std::vector<std::unique_ptr<SubReactor>> reactors;
    reactors.reserve(config_.reactor_threads);
    for (size_t i = 0; i < config_.reactor_threads; ++i) {
        auto reactor = std::make_unique<SubReactor>(handler_, config_);
        if (!reactor->Start(error_message)) {
            for (auto& started : reactors) {
                started->Stop();
            }
            CloseFd(listen_fd);
            ::close(accept_epoll_fd);
            return false;
        }
        reactors.push_back(std::move(reactor));
    }

    epoll_event listen_event {};
    listen_event.events = EPOLLIN | EPOLLET;
    listen_event.data.fd = listen_fd;
    if (::epoll_ctl(accept_epoll_fd, EPOLL_CTL_ADD, listen_fd, &listen_event) != 0) {
        error_message = std::string("epoll_ctl add listen fd failed: ") +
            std::strerror(errno);
        for (auto& reactor : reactors) {
            reactor->Stop();
        }
        CloseFd(listen_fd);
        ::close(accept_epoll_fd);
        return false;
    }

    std::cerr << "local_mcp TCP server listening on "
              << config_.host << ":" << config_.port
              << " with reactor_threads=" << config_.reactor_threads << "\n";

    std::vector<epoll_event> events(kEventBatchSize);
    size_t next_reactor = 0U;
    while (true) {
        const int ready = ::epoll_wait(
            accept_epoll_fd,
            events.data(),
            static_cast<int>(events.size()),
            -1);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            error_message = std::string("acceptor epoll_wait failed: ") + std::strerror(errno);
            break;
        }

        for (int i = 0; i < ready; ++i) {
            if ((events[static_cast<size_t>(i)].events & EPOLLIN) == 0U) {
                continue;
            }

            while (true) {
                sockaddr_in client_addr {};
                socklen_t client_length = sizeof(client_addr);
                const int client_fd = ::accept(
                    listen_fd,
                    reinterpret_cast<sockaddr*>(&client_addr),
                    &client_length);
                if (client_fd < 0) {
                    if (errno == EAGAIN || errno == EWOULDBLOCK) {
                        break;
                    }
                    if (errno == EINTR) {
                        continue;
                    }
                    error_message = std::string("accept failed: ") + std::strerror(errno);
                    goto Shutdown;
                }

                int accepted_fd = client_fd;
                if (!SetNonBlocking(accepted_fd, error_message)) {
                    CloseFd(accepted_fd);
                    goto Shutdown;
                }

                SubReactor& target = *reactors[next_reactor % reactors.size()];
                next_reactor = (next_reactor + 1U) % reactors.size();
                if (!target.EnqueueAcceptedFd(accepted_fd, error_message)) {
                    int fd_to_close = accepted_fd;
                    CloseFd(fd_to_close);
                    goto Shutdown;
                }
            }
        }
    }

Shutdown:
    for (auto& reactor : reactors) {
        reactor->Stop();
    }
    ::close(accept_epoll_fd);
    CloseFd(listen_fd);
    return error_message.empty();
}

}  // namespace local_mcp::transport
