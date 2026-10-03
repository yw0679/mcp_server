# 测试目标的构建定义。
# 该目录集中放置协议、工具和传输层的最小回归测试，
# 让仓库在不依赖额外测试框架的情况下也能通过 CTest 验证核心行为。
add_executable(local_mcp_tests
    test_main.cpp
    ../src/plugins/device_config/DeviceConfigPlugin.cpp
    ../src/plugins/device_status/DeviceStatusPlugin.cpp
    ../src/plugins/environment_sensor/EnvironmentSensorPlugin.cpp
)

target_include_directories(local_mcp_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src/retrieval
    ${PROJECT_SOURCE_DIR}/src/proxy
)

target_link_libraries(local_mcp_tests PRIVATE
    local_mcp_core
    local_mcp_client
    cpphttplib
    Threads::Threads
)

if(BUILD_SEMANTIC_RETRIEVAL)
    target_link_libraries(local_mcp_tests PRIVATE local_mcp_retrieval)
    target_compile_definitions(local_mcp_tests PRIVATE LOCAL_MCP_HAS_SEMANTIC=1)
endif()

if(BUILD_SEMANTIC_PROXY)
    target_link_libraries(local_mcp_tests PRIVATE local_mcp_proxy)
    target_compile_definitions(local_mcp_tests PRIVATE
        LOCAL_MCP_HAS_PROXY=1
        LOCAL_MCP_TEST_PROXY_STDIO_PATH="$<TARGET_FILE:semantic_proxy_stdio>"
    )
endif()

if(BUILD_STDIO_SERVER)
    target_compile_definitions(local_mcp_tests PRIVATE
        LOCAL_MCP_TEST_STDIO_SERVER_PATH="$<TARGET_FILE:local_mcp_server_stdio>"
    )
endif()

if(BUILD_HTTP_SERVER)
    target_compile_definitions(local_mcp_tests PRIVATE
        LOCAL_MCP_TEST_HTTP_SERVER_PATH="$<TARGET_FILE:local_mcp_server_http>"
    )
endif()

local_mcp_apply_defaults(local_mcp_tests)

add_test(NAME local_mcp_tests COMMAND local_mcp_tests)
