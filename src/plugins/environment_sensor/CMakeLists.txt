# 环境传感器动态插件的构建定义。
# 该文件负责生成 environment_sensor .so 插件，
# 供 server 启动后对外暴露 SHT3x 温湿度采集能力。
add_library(local_mcp_plugin_environment_sensor MODULE
    EnvironmentSensorPlugin.cpp
    DynamicPluginEntry.cpp
)

target_include_directories(local_mcp_plugin_environment_sensor PRIVATE
    ${PROJECT_SOURCE_DIR}/include
    ${PROJECT_SOURCE_DIR}/third_party
)

set_target_properties(local_mcp_plugin_environment_sensor PROPERTIES
    PREFIX ""
    OUTPUT_NAME "environment_sensor"
)
local_mcp_apply_defaults(local_mcp_plugin_environment_sensor)
install(TARGETS local_mcp_plugin_environment_sensor LIBRARY DESTINATION plugins)
