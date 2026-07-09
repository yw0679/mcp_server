include_guard(GLOBAL)

find_package(Threads REQUIRED)

set(LOCAL_MCP_CPPHTTPLIB_INCLUDE_DIR "${PROJECT_SOURCE_DIR}/third_party")

# cpp-httplib is header-only. Each target that uses it compiles the methods
# it needs from the header. This INTERFACE library provides the include path
# and required link dependencies.
add_library(cpphttplib INTERFACE)
target_include_directories(cpphttplib
    INTERFACE "${LOCAL_MCP_CPPHTTPLIB_INCLUDE_DIR}"
)
target_link_libraries(cpphttplib
    INTERFACE
        Threads::Threads
        ssl crypto brotlienc brotlidec
)

function(local_mcp_enable_cpphttplib_runtime target_name)
    # Header-only library means no runtime .so to copy.
endfunction()

function(local_mcp_enable_dynamic_plugin_runtime target_name)
    add_custom_command(TARGET "${target_name}" POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory
            $<TARGET_FILE_DIR:${target_name}>/plugins
    )

    foreach(plugin_target IN LISTS ARGN)
        add_custom_command(TARGET "${target_name}" POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:${plugin_target}>
                $<TARGET_FILE_DIR:${target_name}>/plugins
        )
    endforeach()
endfunction()

function(local_mcp_apply_defaults target_name)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options("${target_name}" PRIVATE
            -Wall
            -Wextra
            -Wpedantic
        )
        if(LOCAL_MCP_WARNINGS_AS_ERRORS)
            target_compile_options("${target_name}" PRIVATE -Werror)
        endif()
        if(LOCAL_MCP_ENABLE_ASAN)
            target_compile_options("${target_name}" PRIVATE -fsanitize=address -fno-omit-frame-pointer)
            target_link_options("${target_name}" PRIVATE -fsanitize=address)
        endif()
        if(LOCAL_MCP_ENABLE_UBSAN)
            target_compile_options("${target_name}" PRIVATE -fsanitize=undefined -fno-omit-frame-pointer)
            target_link_options("${target_name}" PRIVATE -fsanitize=undefined)
        endif()
    endif()
endfunction()
