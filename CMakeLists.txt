cmake_minimum_required(VERSION 3.16)
project(local_mcp VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(BUILD_STDIO_SERVER "Build the stdio MCP server." ON)
option(BUILD_HTTP_SERVER "Build the HTTP MCP server." ON)
option(BUILD_DEBUG_CHAT_CLI "Build the stdio debug CLI." ON)
option(BUILD_SEMANTIC_RETRIEVAL "Build the semantic retrieval module." ON)
option(BUILD_SEMANTIC_PROXY "Build the stdio semantic proxy." ON)
option(LOCAL_MCP_ENABLE_TESTS "Build tests with CTest." ON)
option(LOCAL_MCP_WARNINGS_AS_ERRORS "Treat compiler warnings as errors." ON)
option(LOCAL_MCP_ENABLE_ASAN "Enable AddressSanitizer for supported compilers." OFF)
option(LOCAL_MCP_ENABLE_UBSAN "Enable UndefinedBehaviorSanitizer for supported compilers." OFF)

if(BUILD_SEMANTIC_PROXY AND NOT BUILD_SEMANTIC_RETRIEVAL)
    message(FATAL_ERROR "BUILD_SEMANTIC_PROXY requires BUILD_SEMANTIC_RETRIEVAL=ON")
endif()

add_compile_definitions(
    LOCAL_MCP_VERSION="${PROJECT_VERSION}"
    LOCAL_MCP_DEFAULT_CONFIG_PATH="/etc/local_mcp/config.json"
)

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")
include(Dependencies)

add_subdirectory(src)
add_subdirectory(apps)

if(LOCAL_MCP_ENABLE_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

install(FILES README.md DESTINATION .)
install(DIRECTORY config DESTINATION .)
