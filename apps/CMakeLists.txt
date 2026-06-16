# apps 聚合构建入口。
# 该文件只负责把各个最终可执行产品入口拆到独立子目录，
# 让 stdio server、HTTP server 和 chat CLI 分别维护各自的构建配置。
add_subdirectory(server_stdio)
add_subdirectory(server_http)
add_subdirectory(server_tcp)
add_subdirectory(chat_cli)
