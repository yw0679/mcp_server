include_guard(GLOBAL)

find_package(Threads REQUIRED)
find_package(OpenSSL REQUIRED)

set(LOCAL_MCP_CPPHTTPLIB_INCLUDE_DIR "${PROJECT_SOURCE_DIR}/third_party")

# cpp-httplib is header-only. Each target that uses it compiles the methods
# it needs from the header. This INTERFACE library provides the include path
# and required link dependencies.
add_library(cpphttplib INTERFACE)
target_include_directories(cpphttplib
    INTERFACE "${LOCAL_MCP_CPPHTTPLIB_INCLUDE_DIR}"
)
target_compile_definitions(cpphttplib
    INTERFACE CPPHTTPLIB_OPENSSL_SUPPORT
)
target_link_libraries(cpphttplib
    INTERFACE
        Threads::Threads
        OpenSSL::SSL OpenSSL::Crypto brotlienc brotlidec
)

function(local_mcp_enable_cpphttplib_runtime target_name)
    # Header-only library means no runtime .so to copy.
endfunction()

function(local_mcp_enable_dynamic_plugin_runtime target_name)
    # 为每个插件创建一个拷贝专用的自定义 target。
    # 避免使用 $<TARGET_FILE_DIR:${target_name}> — 那会产生对服务
    # 器目标的隐式依赖，导致循环。改用 CMAKE_CURRENT_BINARY_DIR
    # 定位输出目录（调用者 CMakeLists.txt 的构建根）。
    # 服务器通过 add_dependencies 依赖于这些拷贝 target，
    # 构建服务器时它们总会执行，copy_if_different 保证只在文件
    # 真实变化时才写入。
    foreach(plugin_target IN LISTS ARGN)
        set(copy_target "${target_name}_plugin_${plugin_target}")
        add_custom_target("${copy_target}"
            COMMAND ${CMAKE_COMMAND} -E make_directory
                "${CMAKE_CURRENT_BINARY_DIR}/plugins"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:${plugin_target}>"
                "${CMAKE_CURRENT_BINARY_DIR}/plugins/$<TARGET_FILE_NAME:${plugin_target}>"
            DEPENDS "${plugin_target}"
            COMMENT "Copying $<TARGET_FILE_NAME:${plugin_target}> to plugins/"
        )
        add_dependencies("${target_name}" "${copy_target}")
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
