# transport 模块的构建定义。
# 该文件负责把自定义 TCP 分帧协议与 Reactor server 实现加入 local_mcp_core，
# 让 server_tcp 和 client 共享底层传输能力。
target_sources(local_mcp_core PRIVATE
    TcpFraming.cpp
    TcpReactorServer.cpp
)
