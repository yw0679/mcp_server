// 工具语义检索器的私有接口。
// 该头文件声明基于 embedding 的工具索引与 Top-K 检索能力，
// 供设备侧工具筛选模块内部复用，不直接暴露给外部模块。
#ifndef LOCAL_MCP_AGENT_TOOL_SEMANTIC_SELECTOR_H
#define LOCAL_MCP_AGENT_TOOL_SEMANTIC_SELECTOR_H

#include <cstddef>
#include <string>
#include <vector>

#include "local_mcp/core/ToolPlugin.h"

namespace local_mcp::retrieval {

struct ToolSemanticSelectorConfig {
    std::string base_url;
    std::string api_key;
    std::string embedding_model;
    std::string cache_path;
};

struct ToolSemanticMatch {
    ToolDefinition tool;
    double score = 0.0;
};

class ToolSemanticSelector {
public:
    explicit ToolSemanticSelector(ToolSemanticSelectorConfig config);

    void ResetTools(std::vector<ToolDefinition> tools);

    bool SelectToolMatches(const std::string& prompt,
                           int top_k,
                           std::vector<ToolSemanticMatch>& matches,
                           std::string& error_message);

    bool SelectTools(const std::string& prompt,
                     int top_k,
                     std::vector<ToolDefinition>& selected_tools,
                     std::string& error_message);

private:
    bool EnsureIndexReady(std::string& error_message);
    bool FetchEmbeddings(const std::vector<std::string>& inputs,
                         std::vector<std::vector<double>>& embeddings,
                         std::string& error_message) const;

    ToolSemanticSelectorConfig config_;
    std::vector<ToolDefinition> tools_;
    std::vector<std::string> tool_documents_;
    std::vector<std::vector<double>> tool_embeddings_;
    size_t embedding_dimensions_ = 0;
    bool index_ready_ = false;
};

}  // namespace local_mcp::retrieval

#endif
