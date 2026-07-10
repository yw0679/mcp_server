// 工具语义检索器实现。
// 该文件负责把工具名称与描述转成 embedding、在内存中建立向量索引，
// 并基于用户原始问题做 Top-K 相似度检索，筛出最可能相关的工具集合。
#include "ToolSemanticSelector.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <numeric>
#include <sstream>
#include <system_error>
#include <utility>

#include "cpp-httplib/httplib.h"
#include "nlohmann/json.hpp"

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace local_mcp::retrieval {
namespace {

constexpr int kToolEmbeddingCacheVersion = 1;

// 规范化 OpenAI 兼容服务地址，避免重复拼接斜杠。
std::string NormalizeBaseUrl(std::string base_url) {
    while (!base_url.empty() && base_url.back() == '/') {
        base_url.pop_back();
    }
    return base_url;
}

// 构造 embeddings 接口路径，兼容基础地址是否已带 /v1。
std::string BuildEmbeddingsPath(const std::string& base_url) {
    if (base_url.size() >= 3 &&
        base_url.compare(base_url.size() - 3, 3, "/v1") == 0) {
        return "/embeddings";
    }
    return "/v1/embeddings";
}

// 按固定模板构造工具的 embedding 文档，只保留名称和描述。
std::string BuildToolDocument(const ToolDefinition& tool) {
    std::ostringstream document;
    document << tool.name << "\n" << tool.description;
    if (!tool.category.empty()) {
        document << "\ncategory: " << tool.category;
    }
    if (!tool.keywords.empty()) {
        document << "\nkeywords: ";
        for (size_t i = 0; i < tool.keywords.size(); ++i) {
            if (i > 0U) {
                document << ", ";
            }
            document << tool.keywords[i];
        }
    }
    return document.str();
}

// 对向量做 L2 归一化，便于后续直接用点积计算余弦相似度。
bool NormalizeVector(std::vector<double>& values) {
    const double norm = std::sqrt(std::inner_product(
        values.begin(), values.end(), values.begin(), 0.0));
    if (norm <= 0.0) {
        return false;
    }
    for (double& value : values) {
        value /= norm;
    }
    return true;
}

// 解析错误响应，尽可能抽取 OpenAI 兼容接口返回的 message。
std::string ExtractApiErrorMessage(const json& response, int status) {
    if (response.contains("error") && response["error"].is_object()) {
        const auto& error = response["error"];
        if (error.contains("message") && error["message"].is_string()) {
            return error["message"].get<std::string>();
        }
    }

    std::ostringstream oss;
    oss << "Embedding request failed with status " << status << ".";
    return oss.str();
}

// 解析缓存文件中的向量数组，并验证维度与数值类型是否合法。
bool ParseEmbeddingMatrix(const json& value,
                          std::vector<std::vector<double>>& embeddings,
                          size_t& embedding_dimensions) {
    if (!value.is_array()) {
        return false;
    }

    embeddings.clear();
    embeddings.reserve(value.size());
    embedding_dimensions = 0;
    for (const auto& item : value) {
        if (!item.is_array()) {
            return false;
        }

        std::vector<double> embedding;
        embedding.reserve(item.size());
        for (const auto& component : item) {
            if (!component.is_number()) {
                return false;
            }
            embedding.push_back(component.get<double>());
        }

        if (embedding_dimensions == 0U) {
            embedding_dimensions = embedding.size();
            if (embedding_dimensions == 0U) {
                return false;
            }
        } else if (embedding.size() != embedding_dimensions) {
            return false;
        }

        embeddings.push_back(std::move(embedding));
    }

    return true;
}

// 从本地快照缓存加载工具 embedding；任意异常都视为 cache miss。
bool TryLoadEmbeddingCache(const ToolSemanticSelectorConfig& config,
                           const std::vector<std::string>& tool_documents,
                           std::vector<std::vector<double>>& embeddings,
                           size_t& embedding_dimensions) {
    embeddings.clear();
    embedding_dimensions = 0;
    if (config.cache_path.empty()) {
        return false;
    }

    std::ifstream input(config.cache_path);
    if (!input.is_open()) {
        return false;
    }

    json cache;
    try {
        input >> cache;
    } catch (const json::exception&) {
        return false;
    }

    if (!cache.is_object() ||
        cache.value("version", 0) != kToolEmbeddingCacheVersion ||
        cache.value("base_url", "") != NormalizeBaseUrl(config.base_url) ||
        cache.value("embedding_model", "") != config.embedding_model) {
        return false;
    }

    if (!cache.contains("tool_documents") ||
        !cache["tool_documents"].is_array()) {
        return false;
    }

    std::vector<std::string> cached_tool_documents;
    cached_tool_documents.reserve(cache["tool_documents"].size());
    for (const auto& item : cache["tool_documents"]) {
        if (!item.is_string()) {
            return false;
        }
        cached_tool_documents.push_back(item.get<std::string>());
    }
    if (cached_tool_documents != tool_documents) {
        return false;
    }

    if (!cache.contains("embedding_dimensions") ||
        !cache["embedding_dimensions"].is_number_unsigned()) {
        return false;
    }

    size_t parsed_dimensions = 0;
    if (!cache.contains("tool_embeddings") ||
        !ParseEmbeddingMatrix(cache["tool_embeddings"], embeddings, parsed_dimensions)) {
        embeddings.clear();
        return false;
    }
    if (embeddings.size() != tool_documents.size()) {
        embeddings.clear();
        return false;
    }

    const size_t cached_dimensions = cache["embedding_dimensions"].get<size_t>();
    if (cached_dimensions == 0U || cached_dimensions != parsed_dimensions) {
        embeddings.clear();
        return false;
    }

    embedding_dimensions = parsed_dimensions;
    return true;
}

// 把当前工具 embedding 快照写入本地缓存；失败时静默退回内存模式。
void WriteEmbeddingCache(const ToolSemanticSelectorConfig& config,
                         const std::vector<std::string>& tool_documents,
                         const std::vector<std::vector<double>>& embeddings,
                         size_t embedding_dimensions) {
    if (config.cache_path.empty() || embeddings.empty() || embedding_dimensions == 0U) {
        return;
    }

    const fs::path cache_path(config.cache_path);
    const fs::path cache_dir = cache_path.parent_path();
    std::error_code ec;
    if (!cache_dir.empty()) {
        fs::create_directories(cache_dir, ec);
        if (ec) {
            return;
        }
    }

    const fs::path temp_path = cache_path.string() + ".tmp";
    std::ofstream output(temp_path, std::ios::trunc);
    if (!output.is_open()) {
        return;
    }

    output << json({
        {"version", kToolEmbeddingCacheVersion},
        {"base_url", NormalizeBaseUrl(config.base_url)},
        {"embedding_model", config.embedding_model},
        {"tool_documents", tool_documents},
        {"embedding_dimensions", embedding_dimensions},
        {"tool_embeddings", embeddings}
    }).dump();
    output.close();
    if (!output) {
        std::error_code remove_ec;
        fs::remove(temp_path, remove_ec);
        return;
    }

    fs::rename(temp_path, cache_path, ec);
    if (ec) {
        std::error_code remove_ec;
        fs::remove(temp_path, remove_ec);
    }
}

}  // namespace

// 保存 embedding 服务配置，供工具索引和查询向量复用。
ToolSemanticSelector::ToolSemanticSelector(ToolSemanticSelectorConfig config)
    : config_(std::move(config)) {}

// 替换当前工具集并使已有的 embedding 索引失效。
void ToolSemanticSelector::ResetTools(std::vector<ToolDefinition> tools) {
    tools_ = std::move(tools);
    tool_documents_.clear();
    tool_embeddings_.clear();
    embedding_dimensions_ = 0;
    index_ready_ = false;
}

// 保证工具索引存在，再为当前问题生成 query embedding 并返回 Top-K 工具。
bool ToolSemanticSelector::SelectTools(const std::string& prompt,
                                       int top_k,
                                       std::vector<ToolDefinition>& selected_tools,
                                       std::string& error_message) {
    selected_tools.clear();

    std::vector<ToolSemanticMatch> matches;
    if (!SelectToolMatches(prompt, top_k, matches, error_message)) {
        return false;
    }

    selected_tools.reserve(matches.size());
    for (auto& match : matches) {
        selected_tools.push_back(std::move(match.tool));
    }
    return true;
}

bool ToolSemanticSelector::SelectToolMatches(
    const std::string& prompt,
    int top_k,
    std::vector<ToolSemanticMatch>& matches,
    std::string& error_message) {
    matches.clear();

    if (!EnsureIndexReady(error_message)) {
        return false;
    }
    if (tools_.empty()) {
        return true;
    }

    std::vector<std::vector<double>> query_embeddings;
    if (!FetchEmbeddings({prompt}, query_embeddings, error_message)) {
        return false;
    }
    if (query_embeddings.size() != 1U) {
        error_message = "Embedding response did not return exactly one query vector.";
        return false;
    }

    std::vector<double> query = std::move(query_embeddings.front());
    if (query.size() != embedding_dimensions_) {
        error_message = "Embedding dimensions mismatch between query and tool index.";
        return false;
    }
    if (!NormalizeVector(query)) {
        error_message = "Query embedding vector is empty or invalid.";
        return false;
    }

    std::vector<std::pair<double, size_t>> ranked;
    ranked.reserve(tool_embeddings_.size());
    for (size_t i = 0; i < tool_embeddings_.size(); ++i) {
        const double score = std::inner_product(
            query.begin(),
            query.end(),
            tool_embeddings_[i].begin(),
            0.0);
        ranked.emplace_back(score, i);
    }

    std::sort(ranked.begin(), ranked.end(),
              [](const auto& left, const auto& right) {
                  if (left.first == right.first) {
                      return left.second < right.second;
                  }
                  return left.first > right.first;
              });

    const int limited_top_k = std::max(1, std::min(top_k, static_cast<int>(tools_.size())));
    matches.reserve(static_cast<size_t>(limited_top_k));
    for (int i = 0; i < limited_top_k; ++i) {
        const auto& entry = ranked[static_cast<size_t>(i)];
        matches.push_back({
            tools_[entry.second],
            entry.first
        });
    }
    return true;
}

// 如有需要，批量为当前工具列表创建 embedding 索引。
bool ToolSemanticSelector::EnsureIndexReady(std::string& error_message) {
    if (index_ready_) {
        return true;
    }
    if (config_.embedding_model.empty() || config_.base_url.empty()) {
        error_message =
            "Tool retrieval requires both embedding_model and base_url.";
        return false;
    }

    tool_documents_.clear();
    tool_documents_.reserve(tools_.size());
    for (const auto& tool : tools_) {
        tool_documents_.push_back(BuildToolDocument(tool));
    }

    if (tool_documents_.empty()) {
        index_ready_ = true;
        return true;
    }

    if (TryLoadEmbeddingCache(config_,
                              tool_documents_,
                              tool_embeddings_,
                              embedding_dimensions_)) {
        index_ready_ = true;
        return true;
    }

    std::vector<std::vector<double>> embeddings;
    if (!FetchEmbeddings(tool_documents_, embeddings, error_message)) {
        return false;
    }
    if (embeddings.size() != tools_.size()) {
        error_message = "Embedding response did not return one vector per tool.";
        return false;
    }

    embedding_dimensions_ = embeddings.front().size();
    if (embedding_dimensions_ == 0U) {
        error_message = "Embedding response returned empty tool vectors.";
        return false;
    }

    for (auto& embedding : embeddings) {
        if (embedding.size() != embedding_dimensions_) {
            error_message = "Embedding dimensions mismatch between tools.";
            return false;
        }
        if (!NormalizeVector(embedding)) {
            error_message = "Embedding response contained an invalid zero-norm tool vector.";
            return false;
        }
    }

    tool_embeddings_ = std::move(embeddings);
    WriteEmbeddingCache(config_,
                        tool_documents_,
                        tool_embeddings_,
                        embedding_dimensions_);
    index_ready_ = true;
    return true;
}

// 调用 embeddings 接口，把一批文本转换成向量并保持原始顺序。
bool ToolSemanticSelector::FetchEmbeddings(
    const std::vector<std::string>& inputs,
    std::vector<std::vector<double>>& embeddings,
    std::string& error_message) const {
    embeddings.clear();

    const std::string normalized_base_url = NormalizeBaseUrl(config_.base_url);
    httplib::Client client(normalized_base_url);
    if (!client.is_valid()) {
        error_message =
            "Embedding client initialization failed for base URL: " + normalized_base_url;
        return false;
    }

    client.set_bearer_token_auth(config_.api_key.c_str());
    client.set_connection_timeout(10, 0);
    client.set_read_timeout(120, 0);
    client.set_write_timeout(120, 0);

    json response;
    const auto result = client.Post(
        BuildEmbeddingsPath(normalized_base_url).c_str(),
        json({
            {"model", config_.embedding_model},
            {"input", inputs}
        }).dump(),
        "application/json; charset=utf-8");
    if (!result) {
        error_message = "Embedding HTTP request failed.";
        return false;
    }

    try {
        response = json::parse(result->body);
    } catch (const json::exception& e) {
        error_message = std::string("Embedding API returned invalid JSON: ") + e.what();
        return false;
    }

    if (result->status < 200 || result->status >= 300) {
        error_message = ExtractApiErrorMessage(response, result->status);
        return false;
    }

    if (!response.contains("data") || !response["data"].is_array()) {
        error_message = "Embedding API response did not contain a valid data array.";
        return false;
    }

    embeddings.assign(inputs.size(), {});
    std::vector<bool> seen(inputs.size(), false);
    for (const auto& item : response["data"]) {
        if (!item.is_object() ||
            !item.contains("index") || !item["index"].is_number_integer() ||
            !item.contains("embedding") || !item["embedding"].is_array()) {
            error_message = "Embedding API returned an invalid embedding item.";
            return false;
        }

        const int index = item["index"].get<int>();
        if (index < 0 || index >= static_cast<int>(inputs.size())) {
            error_message = "Embedding API returned an out-of-range embedding index.";
            return false;
        }

        std::vector<double> vector_values;
        vector_values.reserve(item["embedding"].size());
        for (const auto& value : item["embedding"]) {
            if (!value.is_number()) {
                error_message = "Embedding API returned a non-numeric vector component.";
                return false;
            }
            vector_values.push_back(value.get<double>());
        }

        embeddings[static_cast<size_t>(index)] = std::move(vector_values);
        seen[static_cast<size_t>(index)] = true;
    }

    if (std::any_of(seen.begin(), seen.end(), [](bool value) { return !value; })) {
        error_message = "Embedding API response was missing vectors for some inputs.";
        return false;
    }
    return true;
}

}  // namespace local_mcp::retrieval
