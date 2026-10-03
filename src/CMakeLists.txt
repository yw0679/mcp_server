# src 聚合构建入口。
# 该文件负责定义核心库、调试客户端库和语义检索模块，
# 并把 core、mcp、retrieval、client、plugins 等模块拆到各自子目录维护。
add_library(local_mcp_core STATIC)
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
local_mcp_apply_defaults(local_mcp_core)

add_library(local_mcp_client STATIC)
target_include_directories(local_mcp_client
    PUBLIC
        ${PROJECT_SOURCE_DIR}/include
        ${PROJECT_SOURCE_DIR}/third_party
)
target_link_libraries(local_mcp_client
    PUBLIC
        local_mcp_core
        Threads::Threads
)
local_mcp_apply_defaults(local_mcp_client)

if(BUILD_SEMANTIC_RETRIEVAL)
    add_library(local_mcp_retrieval STATIC)
    target_include_directories(local_mcp_retrieval
        PUBLIC
            ${PROJECT_SOURCE_DIR}/include
            ${PROJECT_SOURCE_DIR}/third_party
    )
    target_link_libraries(local_mcp_retrieval
        PUBLIC
            local_mcp_core
            cpphttplib
            Threads::Threads
    )
    local_mcp_apply_defaults(local_mcp_retrieval)
endif()

if(BUILD_SEMANTIC_PROXY)
    add_library(local_mcp_proxy STATIC)
    target_include_directories(local_mcp_proxy
        PUBLIC
            ${PROJECT_SOURCE_DIR}/include
            ${PROJECT_SOURCE_DIR}/third_party
        PRIVATE
            ${PROJECT_SOURCE_DIR}/src/retrieval
            ${PROJECT_SOURCE_DIR}/src/client
            ${PROJECT_SOURCE_DIR}/src/proxy
    )
    target_link_libraries(local_mcp_proxy
        PUBLIC
            local_mcp_core
            local_mcp_client
            local_mcp_retrieval
            cpphttplib
            Threads::Threads
    )
    local_mcp_apply_defaults(local_mcp_proxy)
endif()

add_subdirectory(core)
add_subdirectory(mcp)
add_subdirectory(client)
if(BUILD_SEMANTIC_RETRIEVAL)
    add_subdirectory(retrieval)
endif()
if(BUILD_SEMANTIC_PROXY)
    add_subdirectory(proxy)
endif()
add_subdirectory(plugins/filesystem)
add_subdirectory(plugins/device_status)
add_subdirectory(plugins/device_config)
add_subdirectory(plugins/environment_sensor)
add_subdirectory(plugins/tool_inventory)
