# 文件系统动态插件的构建定义。
# 该文件负责生成 filesystem .so 插件，供 server 启动时动态扫描并加载。
add_library(local_mcp_plugin_filesystem MODULE
    DynamicPluginEntry.cpp
    FileReadService.cpp
    FileSearchService.cpp
    FileSystemPlugin.cpp
)

target_include_directories(local_mcp_plugin_filesystem PRIVATE
    ${PROJECT_SOURCE_DIR}/include
    ${PROJECT_SOURCE_DIR}/third_party
)

set_target_properties(local_mcp_plugin_filesystem PROPERTIES
    PREFIX ""
    OUTPUT_NAME "filesystem"
)
local_mcp_apply_defaults(local_mcp_plugin_filesystem)
install(TARGETS local_mcp_plugin_filesystem LIBRARY DESTINATION plugins)
