# client 模块的构建定义。
# 该文件默认只把 stdio 调试 client 加入 local_mcp_client，
# 让 chat CLI 能直接联调本地 MCP server。
target_sources(local_mcp_client PRIVATE
    StdioMcpClient.cpp
)
