# agent 模块的构建定义。
# 该文件负责把大模型路由器与工具语义检索实现加入 local_mcp_client，
# 形成 CLI 到外部 LLM 的决策与检索层能力。
target_sources(local_mcp_client PRIVATE
    OpenAIModelRouter.cpp
    ToolSemanticSelector.cpp
)
