# 实验工具目录动态插件的构建定义。
# 该文件负责生成 experiment_tools .so 插件，供 server 按需动态加载测试工具。
add_library(local_mcp_plugin_experiment MODULE
    DynamicPluginEntry.cpp
    ExperimentToolCatalogPlugin.cpp
)

target_include_directories(local_mcp_plugin_experiment PRIVATE
    ${PROJECT_SOURCE_DIR}/include
    ${PROJECT_SOURCE_DIR}/third_party
)

set_target_properties(local_mcp_plugin_experiment PROPERTIES
    PREFIX ""
    OUTPUT_NAME "experiment_tools"
)
