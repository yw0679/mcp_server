# agent 模块的构建定义。
# 该文件只把工具语义检索实现加入独立目标，
# 方便在设备工具增多时为 AI 缩小候选工具范围。
target_sources(local_mcp_retrieval PRIVATE
    ToolSemanticSelector.cpp
)
