# mcp 协议模块的构建定义。
# 该文件负责把 JSON-RPC 请求处理器实现加入 local_mcp_core，
# 让服务端可以把协议请求映射到内部插件调用。
target_sources(local_mcp_core PRIVATE
    McpRequestHandler.cpp
)
