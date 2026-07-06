# 工具盘点动态插件的构建定义。
# 该文件负责生成 tool_inventory .so 插件，供 server 启动时动态加载。
add_library(local_mcp_plugin_tool_inventory MODULE
    DynamicPluginEntry.cpp
    ToolInventoryPlugin.cpp
)

target_include_directories(local_mcp_plugin_tool_inventory PRIVATE
    ${PROJECT_SOURCE_DIR}/include
    ${PROJECT_SOURCE_DIR}/third_party
)

set_target_properties(local_mcp_plugin_tool_inventory PROPERTIES
    PREFIX ""
    OUTPUT_NAME "tool_inventory"
)
local_mcp_apply_defaults(local_mcp_plugin_tool_inventory)
install(TARGETS local_mcp_plugin_tool_inventory LIBRARY DESTINATION plugins)
