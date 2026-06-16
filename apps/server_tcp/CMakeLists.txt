# TCP MCP 服务入口的构建定义。
# 该文件负责生成 local_mcp_server_tcp，
# 让自定义 Reactor TCP 传输可以作为独立入口启动。
add_executable(local_mcp_server_tcp
    main.cpp
)

target_link_libraries(local_mcp_server_tcp PRIVATE
    local_mcp_core
    Threads::Threads
)

local_mcp_enable_dynamic_plugin_runtime(
    local_mcp_server_tcp
    local_mcp_plugin_calculator
    local_mcp_plugin_filesystem
    local_mcp_plugin_experiment
    local_mcp_plugin_tool_inventory
)
