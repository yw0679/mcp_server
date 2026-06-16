# client 模块的构建定义。
# 该文件负责把 stdio client、HTTP client 和 client 工厂加入 local_mcp_client，
# 形成 CLI 到本地 MCP server 的传输层实现。
target_sources(local_mcp_client PRIVATE
    HttpMcpClient.cpp
    McpClientFactory.cpp
    StdioMcpClient.cpp
    TcpMcpClient.cpp
)
