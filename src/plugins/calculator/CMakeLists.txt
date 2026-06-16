# 计算器动态插件的构建定义。
# 该文件负责生成 calculator .so 插件，供 server 启动时动态扫描并加载。
add_library(local_mcp_plugin_calculator MODULE
    CalculatorPlugin.cpp
    DynamicPluginEntry.cpp
)

target_include_directories(local_mcp_plugin_calculator PRIVATE
    ${PROJECT_SOURCE_DIR}/include
    ${PROJECT_SOURCE_DIR}/third_party
)

set_target_properties(local_mcp_plugin_calculator PROPERTIES
    PREFIX ""
    OUTPUT_NAME "calculator"
)
