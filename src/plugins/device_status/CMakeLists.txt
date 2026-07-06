# 设备状态动态插件的构建定义。
# 该文件负责生成 device_status .so 插件，
# 供 server 启动后对外暴露板子状态采集能力。
add_library(local_mcp_plugin_device_status MODULE
    DeviceStatusPlugin.cpp
    DynamicPluginEntry.cpp
)

target_include_directories(local_mcp_plugin_device_status PRIVATE
    ${PROJECT_SOURCE_DIR}/include
    ${PROJECT_SOURCE_DIR}/third_party
)

set_target_properties(local_mcp_plugin_device_status PROPERTIES
    PREFIX ""
    OUTPUT_NAME "device_status"
)
local_mcp_apply_defaults(local_mcp_plugin_device_status)
install(TARGETS local_mcp_plugin_device_status LIBRARY DESTINATION plugins)
