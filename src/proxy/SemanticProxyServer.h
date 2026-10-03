#ifndef LOCAL_MCP_PROXY_SEMANTIC_PROXY_SERVER_H
#define LOCAL_MCP_PROXY_SEMANTIC_PROXY_SERVER_H

#include <memory>
#include <string>
#include <vector>

#include "ToolSemanticSelector.h"
#include "DownstreamMcpClient.h"
#include "local_mcp/mcp/McpRequestHandler.h"

namespace local_mcp::proxy {

struct SemanticProxyServerConfig {
    retrieval::ToolSemanticSelectorConfig selector_config;
    int top_k_default = 5;
};

class SemanticProxyServer {
public:
    SemanticProxyServer(std::unique_ptr<DownstreamMcpClient> downstream_client,
                        SemanticProxyServerConfig config);

    bool Start(std::string& error_message);

    mcp::McpHandleResult HandleJson(const nlohmann::json& request);
    mcp::McpHandleResult HandleText(const std::string& request_text);

private:
    bool RefreshToolIndex(std::string& error_message);
    bool HandleProxyToolCall(const std::string& name,
                             const nlohmann::json& arguments,
                             ToolCallResult& result,
                             std::string& error_message);
    bool HandleDiscoverTools(const nlohmann::json& arguments,
                             ToolCallResult& result,
                             std::string& error_message);
    bool HandleExecuteTool(const nlohmann::json& arguments,
                           ToolCallResult& result,
                           std::string& error_message);
    bool HandleRefreshToolIndex(ToolCallResult& result,
                                std::string& error_message);

    std::unique_ptr<DownstreamMcpClient> downstream_client_;
    SemanticProxyServerConfig config_;
    retrieval::ToolSemanticSelector selector_;
    std::vector<ToolDefinition> downstream_tools_;
    std::size_t index_version_ = 0;
    std::string refreshed_at_;
    bool started_ = false;
};

}  // namespace local_mcp::proxy

#endif
