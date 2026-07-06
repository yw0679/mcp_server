# 设备配置动态插件的构建定义。
# 该文件负责生成 device_config .so 插件，
# 供 server 启动后对外暴露设备配置读取、校验和应用能力。
add_library(local_mcp_plugin_device_config MODULE
    DeviceConfigPlugin.cpp
    DynamicPluginEntry.cpp
)

target_include_directories(local_mcp_plugin_device_config PRIVATE
    ${PROJECT_SOURCE_DIR}/include
    ${PROJECT_SOURCE_DIR}/third_party
)

set_target_properties(local_mcp_plugin_device_config PROPERTIES
    PREFIX ""
    OUTPUT_NAME "device_config"
)
local_mcp_apply_defaults(local_mcp_plugin_device_config)
install(TARGETS local_mcp_plugin_device_config LIBRARY DESTINATION plugins)
