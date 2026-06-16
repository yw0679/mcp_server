// 手写 epoll Reactor TCP server 接口。
// 该头文件声明 local_mcp 自定义 TCP 传输层的配置与运行入口，
// 供 server_tcp 可执行程序在启动阶段构造并进入事件循环。
#ifndef LOCAL_MCP_TRANSPORT_TCP_REACTOR_SERVER_H
#define LOCAL_MCP_TRANSPORT_TCP_REACTOR_SERVER_H

#include <chrono>
#include <cstddef>
#include <string>

#include "local_mcp/mcp/McpRequestHandler.h"

namespace local_mcp::transport {

struct TcpServerConfig {
    std::string host = "127.0.0.1";
    int port = 4000;
    size_t reactor_threads = 1;
    std::chrono::seconds heartbeat_interval = std::chrono::seconds(5);
    std::chrono::seconds heartbeat_timeout = std::chrono::seconds(15);
};

bool LoadTcpServerConfigFromEnvironment(TcpServerConfig& config,
                                        std::string& error_message);

class TcpReactorServer {
public:
    TcpReactorServer(const mcp::McpRequestHandler& handler,
                     TcpServerConfig config);

    bool Run(std::string& error_message);

private:
    const mcp::McpRequestHandler& handler_;
    TcpServerConfig config_;
};

}  // namespace local_mcp::transport

#endif
