// OpenAI 兼容模型路由器的公开接口。
// 该头文件定义了基于远端大模型的工具选择与答案生成入口，
// 负责读取模型配置、把 MCP 工具转换为函数工具，并驱动多轮工具调用。
#ifndef LOCAL_MCP_AGENT_OPENAI_MODEL_ROUTER_H
#define LOCAL_MCP_AGENT_OPENAI_MODEL_ROUTER_H

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "local_mcp/agent/ChatTurnResult.h"
#include "local_mcp/client/McpClient.h"

namespace local_mcp::agent {

class ToolSemanticSelector;

struct OpenAIModelConfig {
    std::string base_url;
    std::string api_key;
    std::string model;
    std::string embedding_model;
};

struct OpenAIModelRouterOptions {
    bool enable_semantic_retrieval = true;
};

using ToolTraceCallback = std::function<void(const std::string&)>;

class OpenAIModelRouter {
public:
    explicit OpenAIModelRouter(OpenAIModelConfig config,
                               OpenAIModelRouterOptions options = {});
    ~OpenAIModelRouter();

    static bool LoadConfigFromEnvironment(OpenAIModelConfig& config,
                                          std::string& error_message);

    void SetAvailableTools(std::vector<ToolDefinition> tools);

    ChatTurnResult HandleUserPrompt(const std::string& prompt,
                                    McpClient& client,
                                    ToolTraceCallback tool_trace_callback = {});

private:
    bool EnsureToolSelectorReady(std::string& error_message);

    OpenAIModelConfig config_;
    OpenAIModelRouterOptions options_;
    std::vector<ToolDefinition> tools_;
    std::unique_ptr<ToolSemanticSelector> tool_selector_;
};

}  // namespace local_mcp::agent

#endif
