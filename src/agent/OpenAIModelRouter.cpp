// OpenAI 兼容模型路由器实现。
// 该文件负责加载模型配置、向兼容 OpenAI 的聊天接口发起请求，
// 并在模型返回函数调用时通过现有 MCP client 执行工具后继续追问模型。
#include "local_mcp/agent/OpenAIModelRouter.h"

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "cpp-httplib/httplib.h"

#include "ToolSemanticSelector.h"

using json = nlohmann::json;

namespace local_mcp::agent {
namespace {

constexpr int kMaxToolRounds = 4;
constexpr int kRetrievedToolCount = 8;
constexpr char kEmbeddingCachePathEnv[] = "LOCAL_MCP_LLM_EMBEDDING_CACHE_PATH";

struct ChatCompletionUsage {
    bool available = false;
    int total_tokens = 0;
};

struct ChatCompletionResult {
    json response;
    ChatCompletionUsage usage;
};

struct UsageAccumulator {
    bool saw_usage = false;
    bool missing_usage = false;
    int total_tokens = 0;
};

struct TextToolCallParseResult {
    bool found = false;
    bool ok = true;
    json tool_calls = json::array();
    std::string visible_text;
    std::string error_message;
};

// 去掉配置值或用户输入首尾的空白字符。
std::string Trim(std::string value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return "";
    }
    const auto last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}

// 解析工具 embedding 快照缓存路径，默认落到用户缓存目录。
std::string ResolveEmbeddingCachePath() {
    const char* explicit_path = std::getenv(kEmbeddingCachePathEnv);
    if (explicit_path != nullptr) {
        const std::string path = Trim(explicit_path);
        if (!path.empty()) {
            return path;
        }
    }

    const char* xdg_cache_home = std::getenv("XDG_CACHE_HOME");
    if (xdg_cache_home != nullptr) {
        const std::string cache_home = Trim(xdg_cache_home);
        if (!cache_home.empty()) {
            return (std::filesystem::path(cache_home) /
                    "local_mcp" /
                    "tool_embedding_cache.json").string();
        }
    }

    const char* home = std::getenv("HOME");
    if (home != nullptr) {
        const std::string home_dir = Trim(home);
        if (!home_dir.empty()) {
            return (std::filesystem::path(home_dir) /
                    ".cache" /
                    "local_mcp" /
                    "tool_embedding_cache.json").string();
        }
    }

    return "";
}

// 把文本中的 <tool_call>...</tool_call> 片段解析成标准 tool_calls，
// 兼容部分模型把函数调用以普通文本形式输出的情况。
TextToolCallParseResult ParseToolCallsFromTaggedText(const std::string& text) {
    constexpr const char* kStartTag = "<tool_call>";
    constexpr const char* kEndTag = "</tool_call>";

    TextToolCallParseResult result;
    std::ostringstream visible_text;
    size_t cursor = 0;
    int synthetic_index = 0;

    while (true) {
        const size_t start = text.find(kStartTag, cursor);
        if (start == std::string::npos) {
            visible_text << text.substr(cursor);
            break;
        }

        result.found = true;
        visible_text << text.substr(cursor, start - cursor);

        const size_t payload_start = start + std::char_traits<char>::length(kStartTag);
        const size_t end = text.find(kEndTag, payload_start);
        if (end == std::string::npos) {
            result.ok = false;
            result.error_message =
                "文本工具调用缺少结束标签 </tool_call>。";
            return result;
        }

        const std::string payload = Trim(text.substr(payload_start, end - payload_start));
        if (payload.empty()) {
            result.ok = false;
            result.error_message = "文本工具调用标签内缺少 JSON 内容。";
            return result;
        }

        json call_object;
        try {
            call_object = json::parse(payload);
        } catch (const json::exception& e) {
            result.ok = false;
            std::ostringstream oss;
            oss << "文本工具调用里的 JSON 不合法: " << e.what();
            result.error_message = oss.str();
            return result;
        }

        if (!call_object.is_object()) {
            result.ok = false;
            result.error_message = "文本工具调用 JSON 必须是对象。";
            return result;
        }
        if (!call_object.contains("name") || !call_object["name"].is_string()) {
            result.ok = false;
            result.error_message = "文本工具调用缺少字符串类型的 name 字段。";
            return result;
        }

        std::string arguments_text = "{}";
        if (call_object.contains("arguments")) {
            const auto& arguments = call_object["arguments"];
            if (arguments.is_string()) {
                arguments_text = arguments.get<std::string>();
            } else {
                arguments_text = arguments.dump();
            }
        }

        ++synthetic_index;
        result.tool_calls.push_back({
            {"id", "text_tool_call_" + std::to_string(synthetic_index)},
            {"type", "function"},
            {"function", {
                {"name", call_object["name"].get<std::string>()},
                {"arguments", arguments_text}
            }}
        });

        cursor = end + std::char_traits<char>::length(kEndTag);
    }

    result.visible_text = Trim(visible_text.str());
    return result;
}

// 判断是否开启原始 LLM 响应调试输出。
bool IsRawLlmDebugEnabled() {
    const char* value = std::getenv("LOCAL_MCP_DEBUG_LLM_RAW");
    if (value == nullptr) {
        return false;
    }

    const std::string normalized = Trim(value);
    return normalized == "1" ||
           normalized == "true" ||
           normalized == "TRUE" ||
           normalized == "on" ||
           normalized == "ON";
}

// 规范化模型服务基础地址，移除尾部多余的斜杠。
std::string NormalizeBaseUrl(std::string base_url) {
    while (!base_url.empty() && base_url.back() == '/') {
        base_url.pop_back();
    }
    return base_url;
}

// 根据基础地址拼出聊天补全接口路径，兼容带或不带 /v1 的配置。
std::string BuildChatCompletionsPath(const std::string& base_url) {
    if (base_url.size() >= 3 &&
        base_url.compare(base_url.size() - 3, 3, "/v1") == 0) {
        return "/chat/completions";
    }
    return "/v1/chat/completions";
}

// 把 MCP 工具定义转换为 OpenAI function tool schema。
json BuildToolSchema(const ToolDefinition& tool) {
    return {
        {"type", "function"},
        {"function", {
            {"name", tool.name},
            {"description", tool.description},
            {"parameters", tool.input_schema}
        }}
    };
}

// 组装发给大模型的请求体，包含消息历史和可调用工具列表。
json BuildRequestBody(const OpenAIModelConfig& config,
                      const json& messages,
                      const std::vector<ToolDefinition>& tools) {
    json tool_array = json::array();
    for (const auto& tool : tools) {
        tool_array.push_back(BuildToolSchema(tool));
    }

    json body = {
        {"model", config.model},
        {"messages", messages},
        {"tool_choice", "auto"},
        {"parallel_tool_calls", false},
        {"temperature", 0}
    };
    if (!tool_array.empty()) {
        body["tools"] = tool_array;
    }
    return body;
}

// 从聊天响应中提取 total_tokens，供 CLI 在回答后输出。
ChatCompletionUsage ExtractUsage(const json& response) {
    ChatCompletionUsage usage;
    if (!response.contains("usage") || !response["usage"].is_object()) {
        return usage;
    }

    const auto& usage_object = response["usage"];
    if (!usage_object.contains("total_tokens") ||
        !usage_object["total_tokens"].is_number_integer()) {
        return usage;
    }

    usage.available = true;
    usage.total_tokens = usage_object["total_tokens"].get<int>();
    return usage;
}

// 把单轮 total_tokens 叠加到整个会话轮次上。
void AccumulateUsage(const ChatCompletionUsage& usage,
                     UsageAccumulator& accumulator) {
    if (!usage.available) {
        accumulator.missing_usage = true;
        return;
    }

    accumulator.saw_usage = true;
    accumulator.total_tokens += usage.total_tokens;
}

// 根据 usage 累加状态决定是否向上层返回 total_tokens。
std::optional<int> BuildTotalTokens(const UsageAccumulator& accumulator) {
    if (!accumulator.saw_usage || accumulator.missing_usage) {
        return std::nullopt;
    }
    return accumulator.total_tokens;
}

// 构造统一的轮次结果，兼容是否拿到 total_tokens 两种情况。
ChatTurnResult MakeTurnResult(
    std::string text,
    std::optional<int> total_tokens = std::nullopt,
    std::vector<std::string> tool_trace_lines = {}) {
    ChatTurnResult result;
    result.text = std::move(text);
    result.total_tokens = total_tokens;
    result.tool_trace_lines = std::move(tool_trace_lines);
    return result;
}

// 把原始 JSON 响应打印到 stderr，便于排查 provider 返回格式差异。
void PrintRawLlmResponse(const std::string& reason,
                         const json& response) {
    std::cerr << "[local_mcp][llm-debug] " << reason << "\n"
              << response.dump(2) << "\n";
}

// 把原始 HTTP body 打印到 stderr，便于定位非 JSON 或解析失败场景。
void PrintRawLlmBody(const std::string& reason,
                     const std::string& body) {
    std::cerr << "[local_mcp][llm-debug] " << reason << "\n"
              << body << "\n";
}

// 调用兼容 OpenAI 的聊天接口，并校验响应里是否带有 assistant message。
bool SendChatCompletion(const OpenAIModelConfig& config,
                        const json& messages,
                        const std::vector<ToolDefinition>& tools,
                        ChatCompletionResult& result,
                        std::string& error_message) {
    const std::string normalized_base_url = NormalizeBaseUrl(config.base_url);
    httplib::Client client(normalized_base_url);
    if (!client.is_valid()) {
        error_message = "LLM client initialization failed for base URL: " + normalized_base_url;
        return false;
    }

    client.set_bearer_token_auth(config.api_key.c_str());
    client.set_connection_timeout(10, 0);
    client.set_read_timeout(120, 0);
    client.set_write_timeout(120, 0);

    const auto http_result = client.Post(
        BuildChatCompletionsPath(normalized_base_url).c_str(),
        BuildRequestBody(config, messages, tools).dump(),
        "application/json; charset=utf-8");
    if (!http_result) {
        error_message = "LLM HTTP request failed.";
        return false;
    }

    try {
        result.response = json::parse(http_result->body);
    } catch (const json::exception& e) {
        PrintRawLlmBody("LLM response body is not valid JSON.", http_result->body);
        error_message = std::string("LLM returned invalid JSON: ") + e.what();
        return false;
    }

    if (IsRawLlmDebugEnabled()) {
        std::ostringstream oss;
        oss << "Full raw LLM response (HTTP " << http_result->status << ").";
        PrintRawLlmResponse(oss.str(), result.response);
    }

    if (http_result->status < 200 || http_result->status >= 300) {
        PrintRawLlmResponse("LLM request returned a non-2xx response.", result.response);
        if (result.response.contains("error") && result.response["error"].is_object()) {
            const auto& error = result.response["error"];
            if (error.contains("message") && error["message"].is_string()) {
                error_message = error["message"].get<std::string>();
                return false;
            }
        }
        std::ostringstream oss;
        oss << "LLM HTTP request failed with status " << http_result->status << ".";
        error_message = oss.str();
        return false;
    }

    if (!result.response.contains("choices") || !result.response["choices"].is_array() ||
        result.response["choices"].empty() || !result.response["choices"][0].is_object() ||
        !result.response["choices"][0].contains("message") ||
        !result.response["choices"][0]["message"].is_object()) {
        PrintRawLlmResponse("LLM response is missing choices[0].message.",
                            result.response);
        error_message = "LLM response did not contain a valid assistant message.";
        return false;
    }

    result.usage = ExtractUsage(result.response);
    return true;
}

// 从模型返回消息中提取需要保留到下一轮上下文的 assistant 内容。
json ExtractAssistantMessageForHistory(const json& message) {
    json assistant = {
        {"role", "assistant"}
    };

    if (message.contains("content")) {
        assistant["content"] = message["content"];
    }
    if (message.contains("tool_calls")) {
        assistant["tool_calls"] = message["tool_calls"];
    }
    return assistant;
}

// 从指定消息字段中提取可展示文本，兼容字符串和分段数组格式。
std::string ExtractTextField(const json& message, const char* field_name) {
    if (!message.contains(field_name)) {
        return "";
    }

    const auto& content = message[field_name];
    if (content.is_string()) {
        return content.get<std::string>();
    }
    if (content.is_array()) {
        std::ostringstream oss;
        for (const auto& item : content) {
            if (item.is_object() && item.value("type", "") == "text" &&
                item.contains("text") && item["text"].is_string()) {
                oss << item["text"].get<std::string>();
            }
        }
        return oss.str();
    }
    return "";
}

// 从模型消息中抽取最终可展示的文本，优先标准 content，
// 对部分兼容接口把答案放到 reasoning_content 的情况做回退兼容。
std::string ExtractFinalText(const json& message) {
    const std::string content_text = ExtractTextField(message, "content");
    if (!content_text.empty()) {
        return content_text;
    }
    return ExtractTextField(message, "reasoning_content");
}

// 尝试从指定字段里提取 <tool_call> 文本并提升为标准 tool_calls 结构。
bool PromoteTextToolCallsFromField(json& message,
                                   const char* field_name,
                                   std::string& error_message) {
    const std::string source_text = ExtractTextField(message, field_name);
    if (source_text.empty()) {
        return false;
    }

    const TextToolCallParseResult parse_result =
        ParseToolCallsFromTaggedText(source_text);
    if (!parse_result.found) {
        return false;
    }
    if (!parse_result.ok) {
        error_message = parse_result.error_message;
        return true;
    }

    message["tool_calls"] = parse_result.tool_calls;
    if (parse_result.visible_text.empty()) {
        message[field_name] = nullptr;
    } else {
        message[field_name] = parse_result.visible_text;
    }

    if (std::string(field_name) == "reasoning_content" &&
        (!message.contains("content") || message["content"].is_null())) {
        message["content"] = parse_result.visible_text.empty()
            ? json(nullptr)
            : json(parse_result.visible_text);
    }

    return true;
}

// 如果模型把工具调用写进文本字段中，则提升为标准 tool_calls 结构，
// 同时兼容 content 和 reasoning_content 两种承载位置。
bool PromoteTextToolCalls(json& message, std::string& error_message) {
    if (PromoteTextToolCallsFromField(message, "content", error_message)) {
        return true;
    }
    return PromoteTextToolCallsFromField(message, "reasoning_content", error_message);
}

// 生成紧凑的单行工具结果摘要，便于 CLI 展示工具调用进展。
std::string BuildToolResultPreview(const std::string& text) {
    std::string preview = Trim(text);
    const size_t newline = preview.find('\n');
    if (newline != std::string::npos) {
        preview = preview.substr(0, newline);
    }
    constexpr size_t kMaxPreviewLength = 120;
    if (preview.size() > kMaxPreviewLength) {
        preview = preview.substr(0, kMaxPreviewLength - 3) + "...";
    }
    return preview;
}

// 记录一条工具调用轨迹，同时在需要时实时推送给上层 CLI。
void EmitToolTrace(std::vector<std::string>& tool_trace_lines,
                   const ToolTraceCallback& tool_trace_callback,
                   std::string line) {
    tool_trace_lines.push_back(line);
    if (tool_trace_callback) {
        tool_trace_callback(line);
    }
}

}  // namespace

// 保存一份模型配置，供后续请求远端聊天接口时复用。
OpenAIModelRouter::OpenAIModelRouter(OpenAIModelConfig config,
                                     OpenAIModelRouterOptions options)
    : config_(std::move(config)),
      options_(std::move(options)) {}

// 在实现文件中析构 selector，避免在头文件暴露私有实现细节。
OpenAIModelRouter::~OpenAIModelRouter() = default;

// 从环境变量读取基础地址、密钥、模型名和 embedding 模型。
bool OpenAIModelRouter::LoadConfigFromEnvironment(OpenAIModelConfig& config,
                                                  std::string& error_message) {
    const char* base_url = std::getenv("LOCAL_MCP_LLM_BASE_URL");
    const char* api_key = std::getenv("LOCAL_MCP_LLM_API_KEY");
    const char* model = std::getenv("LOCAL_MCP_LLM_MODEL");
    const char* embedding_model = std::getenv("LOCAL_MCP_LLM_EMBEDDING_MODEL");

    if (base_url == nullptr || api_key == nullptr || model == nullptr) {
        error_message =
            "LLM config is incomplete. Need base URL, API key, and model name.";
        return false;
    }

    config.base_url = Trim(base_url);
    config.api_key = Trim(api_key);
    config.model = Trim(model);
    config.embedding_model = embedding_model == nullptr ? "" : Trim(embedding_model);
    if (config.base_url.empty() || config.api_key.empty() || config.model.empty()) {
        error_message =
            "LLM config is incomplete. Need base URL, API key, and model name.";
        return false;
    }

    return true;
}

// 保存当前会话可用的 MCP 工具，并使已有的语义索引失效。
void OpenAIModelRouter::SetAvailableTools(std::vector<ToolDefinition> tools) {
    tools_ = std::move(tools);
    if (tool_selector_) {
        tool_selector_->ResetTools(tools_);
    }
}

// 确保语义检索器已创建并绑定最新工具集。
bool OpenAIModelRouter::EnsureToolSelectorReady(std::string& error_message) {
    if (!tool_selector_) {
        tool_selector_ = std::make_unique<ToolSemanticSelector>(
            ToolSemanticSelectorConfig{
                config_.base_url,
                config_.api_key,
                config_.embedding_model,
                ResolveEmbeddingCachePath()
            });
        tool_selector_->ResetTools(tools_);
    }

    (void)error_message;
    return true;
}

// 驱动“模型回答 - 工具调用 - 继续追问”的多轮交互直到得到最终答复。
ChatTurnResult OpenAIModelRouter::HandleUserPrompt(
    const std::string& prompt,
    McpClient& client,
    ToolTraceCallback tool_trace_callback) {
    if (prompt.empty()) {
        return MakeTurnResult("请输入要查询的文件名或要读取的文件路径。");
    }

    std::vector<ToolDefinition> tools_for_request = tools_;

    std::string error_message;
    if (options_.enable_semantic_retrieval) {
        if (!EnsureToolSelectorReady(error_message)) {
            return MakeTurnResult("初始化语义检索模块失败:\n" + error_message);
        }
        if (!tool_selector_->SelectTools(
                prompt,
                kRetrievedToolCount,
                tools_for_request,
                error_message)) {
            return MakeTurnResult("工具语义检索失败:\n" + error_message);
        }
    }

    json messages = json::array({
        {
            {"role", "system"},
            {"content",
             "你是一个支持mcp工具调用的助手。"
             "用户问你有哪些工具时调用工具'get_tool_inventor'进行回答"
             "最终回答使用中文。"}
        },
        {
            {"role", "user"},
            {"content", prompt}
        }
    });

    UsageAccumulator usage_accumulator;
    std::vector<std::string> tool_trace_lines;

    for (int round = 0; round < kMaxToolRounds; ++round) {
        ChatCompletionResult completion;
        if (!SendChatCompletion(config_, messages, tools_for_request, completion, error_message)) {
            return MakeTurnResult(
                "调用大模型失败:\n" + error_message,
                BuildTotalTokens(usage_accumulator),
                std::move(tool_trace_lines));
        }
        AccumulateUsage(completion.usage, usage_accumulator);

        json message = completion.response["choices"][0]["message"];
        std::string text_tool_call_error;
        const bool promoted_text_tool_calls =
            PromoteTextToolCalls(message, text_tool_call_error);
        if (promoted_text_tool_calls && !text_tool_call_error.empty()) {
            PrintRawLlmResponse("Assistant returned malformed <tool_call> text.",
                                completion.response);
            return MakeTurnResult(
                "大模型返回的 <tool_call> 文本无法解析:\n" + text_tool_call_error,
                BuildTotalTokens(usage_accumulator),
                std::move(tool_trace_lines));
        }

        bool has_tool_calls =
            message.contains("tool_calls") &&
            message["tool_calls"].is_array() &&
            !message["tool_calls"].empty();

        if (!has_tool_calls) {
            const std::string content = ExtractFinalText(message);
            if (!content.empty()) {
                return MakeTurnResult(
                    content,
                    BuildTotalTokens(usage_accumulator),
                    std::move(tool_trace_lines));
            }
            PrintRawLlmResponse("Assistant message had neither readable content nor tool_calls.",
                                completion.response);
            return MakeTurnResult("大模型没有返回可读内容。",
                                  BuildTotalTokens(usage_accumulator),
                                  std::move(tool_trace_lines));
        }

        messages.push_back(ExtractAssistantMessageForHistory(message));

        for (const auto& tool_call : message["tool_calls"]) {
            if (!tool_call.is_object() ||
                !tool_call.contains("id") || !tool_call["id"].is_string() ||
                !tool_call.contains("function") || !tool_call["function"].is_object()) {
                PrintRawLlmResponse("Assistant returned an unparseable tool_call.",
                                    completion.response);
                return MakeTurnResult("大模型返回了无法解析的工具调用。",
                                      BuildTotalTokens(usage_accumulator),
                                      std::move(tool_trace_lines));
            }

            const auto& function = tool_call["function"];
            if (!function.contains("name") || !function["name"].is_string()) {
                PrintRawLlmResponse("Assistant tool_call is missing function.name.",
                                    completion.response);
                return MakeTurnResult("大模型返回的工具调用缺少函数名。",
                                      BuildTotalTokens(usage_accumulator),
                                      std::move(tool_trace_lines));
            }

            const std::string tool_name = function["name"].get<std::string>();

            json arguments = json::object();
            if (function.contains("arguments") && function["arguments"].is_string()) {
                const std::string argument_text = function["arguments"].get<std::string>();
                if (!argument_text.empty()) {
                    try {
                        arguments = json::parse(argument_text);
                    } catch (const json::exception& e) {
                        PrintRawLlmResponse("Assistant tool_call arguments are not valid JSON.",
                                            completion.response);
                        std::ostringstream oss;
                        oss << "大模型返回的工具参数不是合法 JSON: " << e.what();
                        return MakeTurnResult(
                            oss.str(),
                            BuildTotalTokens(usage_accumulator),
                            std::move(tool_trace_lines));
                    }
                }
            }

            {
                std::ostringstream oss;
                oss << "[tool] 调用 " << tool_name
                    << " arguments=" << arguments.dump();
                EmitToolTrace(tool_trace_lines, tool_trace_callback, oss.str());
            }

            ToolCallResult tool_result;
            if (!client.CallTool(tool_name,
                                 arguments,
                                 tool_result,
                                 error_message)) {
                tool_result.is_error = true;
                tool_result.text = "MCP tool call failed: " + error_message;
            }

            {
                std::ostringstream oss;
                oss << "[tool] "
                    << (tool_result.is_error ? "完成(失败) " : "完成(成功) ")
                    << tool_name;
                const std::string preview = BuildToolResultPreview(tool_result.text);
                if (!preview.empty()) {
                    oss << " result=" << preview;
                }
                EmitToolTrace(tool_trace_lines, tool_trace_callback, oss.str());
            }

            messages.push_back({
                {"role", "tool"},
                {"tool_call_id", tool_call["id"]},
                {"content", tool_result.text}
            });
        }
    }

    return MakeTurnResult("大模型工具调用轮数超过上限，已停止。",
                          BuildTotalTokens(usage_accumulator),
                          std::move(tool_trace_lines));
}

}  // namespace local_mcp::agent
