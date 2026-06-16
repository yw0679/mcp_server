# src 聚合构建入口。
# 该文件负责定义核心库与客户端库两个静态库目标，
# 并把 core、mcp、agent、client、plugins 等模块拆到各自子目录维护。
add_library(local_mcp_core STATIC)
add_library(local_mcp_client STATIC)

target_include_directories(local_mcp_core
    PUBLIC
        ${PROJECT_SOURCE_DIR}/include
        ${PROJECT_SOURCE_DIR}/third_party
)

target_link_libraries(local_mcp_core
    PUBLIC
        Threads::Threads
        ${CMAKE_DL_LIBS}
)

target_include_directories(local_mcp_client
    PUBLIC
        ${PROJECT_SOURCE_DIR}/include
        ${PROJECT_SOURCE_DIR}/third_party
)

target_link_libraries(local_mcp_client
    PUBLIC
        local_mcp_core
        cpphttplib
        Threads::Threads
)

add_subdirectory(core)
add_subdirectory(mcp)
add_subdirectory(agent)
add_subdirectory(client)
add_subdirectory(transport)
add_subdirectory(plugins/calculator)
add_subdirectory(plugins/filesystem)
add_subdirectory(plugins/experiment)
add_subdirectory(plugins/tool_inventory)
