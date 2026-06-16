# chat_cli 可执行程序的构建定义。
# 该文件负责生成交互式聊天入口，并链接 local_mcp_client，
# 同时复制 HTTP transport 运行时依赖，保证本地直接可执行。
add_executable(local_mcp_chat_cli
    main.cpp
)

target_link_libraries(local_mcp_chat_cli PRIVATE
    local_mcp_client
)

local_mcp_enable_cpphttplib_runtime(local_mcp_chat_cli)
