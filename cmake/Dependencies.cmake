include_guard(GLOBAL)

find_package(Threads REQUIRED)

set(LOCAL_MCP_CPPHTTPLIB_LIBRARY_PATH
    "${PROJECT_SOURCE_DIR}/third_party/cpp-httplib/lib/libcpp-httplib.so.0.10.3"
)

set(LOCAL_MCP_CPPHTTPLIB_SONAME_PATH
    "${PROJECT_SOURCE_DIR}/third_party/cpp-httplib/lib/libcpp-httplib.so.0"
)

add_library(cpphttplib SHARED IMPORTED GLOBAL)
set_target_properties(cpphttplib PROPERTIES
    IMPORTED_LOCATION "${LOCAL_MCP_CPPHTTPLIB_LIBRARY_PATH}"
    INTERFACE_INCLUDE_DIRECTORIES "${PROJECT_SOURCE_DIR}/third_party"
)

function(local_mcp_enable_cpphttplib_runtime target_name)
    set_target_properties("${target_name}" PROPERTIES BUILD_RPATH "$ORIGIN")

    add_custom_command(TARGET "${target_name}" POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${LOCAL_MCP_CPPHTTPLIB_LIBRARY_PATH}"
            $<TARGET_FILE_DIR:${target_name}>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${LOCAL_MCP_CPPHTTPLIB_SONAME_PATH}"
            $<TARGET_FILE_DIR:${target_name}>
    )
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
