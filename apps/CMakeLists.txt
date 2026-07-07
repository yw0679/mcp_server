# apps 聚合构建入口。
# 该文件只负责把各个最终可执行产品入口拆到独立子目录，
# 让 stdio server、HTTP server 和调试 CLI 分别维护各自的构建配置。
if(BUILD_STDIO_SERVER)
    add_subdirectory(server_stdio)
endif()

if(BUILD_HTTP_SERVER)
    add_subdirectory(server_http)
endif()

if(BUILD_DEBUG_CHAT_CLI)
    add_subdirectory(chat_cli)
endif()

if(BUILD_SEMANTIC_PROXY)
    add_subdirectory(proxy_stdio)
endif()
