add_executable(semantic_proxy_stdio
    main.cpp
)

target_include_directories(semantic_proxy_stdio PRIVATE
    ${PROJECT_SOURCE_DIR}/src/retrieval
    ${PROJECT_SOURCE_DIR}/src/proxy
)

target_link_libraries(semantic_proxy_stdio PRIVATE
    local_mcp_proxy
)

local_mcp_apply_defaults(semantic_proxy_stdio)

install(TARGETS semantic_proxy_stdio RUNTIME DESTINATION bin)
