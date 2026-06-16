// 对话轮次结果的公共结构。
// 该头文件定义 CLI 统一消费的回答文本与 token 结果结构，
// 让上层只需要关心回答内容和最终的 total_tokens。
#ifndef LOCAL_MCP_AGENT_CHAT_TURN_RESULT_H
#define LOCAL_MCP_AGENT_CHAT_TURN_RESULT_H

#include <optional>
#include <string>
#include <vector>
namespace local_mcp::agent {

struct ChatTurnResult {
    std::string text;
    std::optional<int> total_tokens;
    std::vector<std::string> tool_trace_lines;
};

}  // namespace local_mcp::agent

#endif
