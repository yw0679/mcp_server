# chat_cli 可执行程序的构建定义。
# 该文件负责生成基于 stdio 的本地调试入口，并链接 local_mcp_client。
add_executable(local_mcp_chat_cli
    main.cpp
)

target_link_libraries(local_mcp_chat_cli PRIVATE
    local_mcp_client
)
local_mcp_apply_defaults(local_mcp_chat_cli)

install(TARGETS local_mcp_chat_cli RUNTIME DESTINATION bin)
