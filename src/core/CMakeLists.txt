# core 模块的构建定义。
# 该文件负责把插件注册中心与动态插件加载器实现加入 local_mcp_core，
# 作为整个服务端工具管理层的基础能力。
target_sources(local_mcp_core PRIVATE
    DynamicToolPluginLoader.cpp
    PluginRegistry.cpp
    ServerRuntime.cpp
)
