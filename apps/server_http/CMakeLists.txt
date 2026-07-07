# HTTP MCP 服务入口的构建定义。
# 该文件负责生成 local_mcp_server_http，
# 并为 HTTP 模式补齐 cpp-httplib 与线程库等运行依赖。
add_executable(local_mcp_server_http
    main.cpp
)

target_link_libraries(local_mcp_server_http PRIVATE
    local_mcp_core
    cpphttplib
    Threads::Threads
)
local_mcp_apply_defaults(local_mcp_server_http)

local_mcp_enable_cpphttplib_runtime(local_mcp_server_http)
local_mcp_enable_dynamic_plugin_runtime(
    local_mcp_server_http
    local_mcp_plugin_filesystem
    local_mcp_plugin_device_status
    local_mcp_plugin_device_config
    local_mcp_plugin_environment_sensor
    local_mcp_plugin_tool_inventory
)

install(TARGETS local_mcp_server_http RUNTIME DESTINATION bin)
install(FILES
    "${LOCAL_MCP_CPPHTTPLIB_LIBRARY_PATH}"
    "${LOCAL_MCP_CPPHTTPLIB_SONAME_PATH}"
    DESTINATION bin
)
