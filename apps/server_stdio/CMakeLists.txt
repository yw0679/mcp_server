# stdio MCP 服务入口的构建定义。
# 该文件负责生成 local_mcp_server_stdio，
# 让本地子进程模式可以通过标准输入输出承接 JSON-RPC 请求。
add_executable(local_mcp_server_stdio
    main.cpp
)

target_link_libraries(local_mcp_server_stdio PRIVATE
    local_mcp_core
)
local_mcp_apply_defaults(local_mcp_server_stdio)

local_mcp_enable_dynamic_plugin_runtime(
    local_mcp_server_stdio
    local_mcp_plugin_filesystem
    local_mcp_plugin_device_status
    local_mcp_plugin_device_config
    local_mcp_plugin_environment_sensor
    local_mcp_plugin_tool_inventory
)

install(TARGETS local_mcp_server_stdio RUNTIME DESTINATION bin)
