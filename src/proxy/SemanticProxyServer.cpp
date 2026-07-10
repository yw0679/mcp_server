#include "SemanticProxyServer.h"

#include <algorithm>
#include <ctime>
#include <sstream>
#include <utility>

using json = nlohmann::json;

namespace {

constexpr char kProtocolVersion[] = "2024-11-05";
constexpr char kServerName[] = "local_mcp_semantic_proxy";
constexpr char kServerVersion[] = "2.0.0";

json MakeBaseResponse(const json& request) {
    json response = {
        {"jsonrpc", "2.0"}
    };
    if (request.is_object() && request.contains("id")) {
        response["id"] = request["id"];
    }
    return response;
}

json MakeErrorResponse(const json& request,
                       int code,
                       const std::string& message) {
    json response = MakeBaseResponse(request);
    response["error"] = {
        {"code", code},
        {"message", message}
    };
    return response;
}

json MakeToolResult(const local_mcp::ToolCallResult& result) {
    return {
        {"content", json::array({
            {
                {"type", "text"},
                {"text", result.text}
            }
        })},
        {"isError", result.is_error}
    };
}

void SetInvalidParams(json& response, const std::string& message) {
    response["error"] = {
        {"code", -32602},
        {"message", message}
    };
}

bool IsNotificationMethod(const std::string& method) {
    return method.rfind("notifications/", 0) == 0;
}

bool ExtractArguments(const json& params,
                      json& arguments,
                      json& response) {
    arguments = json::object();
    if (!params.contains("arguments")) {
        return true;
    }
    if (!params["arguments"].is_object()) {
        SetInvalidParams(response, "Invalid params: arguments must be an object");
        return false;
    }
    arguments = params["arguments"];
    return true;
}

json BuildInitializeResult() {
    return {
        {"protocolVersion", kProtocolVersion},
        {"serverInfo", {
            {"name", kServerName},
            {"version", kServerVersion}
        }},
        {"capabilities", {
            {"tools", json::object()}
        }}
    };
}

json BuildToolsResult(const std::vector<local_mcp::ToolDefinition>& tools) {
    json tool_array = json::array();
    for (const auto& tool : tools) {
        json tool_json = {
            {"name", tool.name},
            {"description", tool.description},
            {"inputSchema", tool.input_schema}
        };
        if (!tool.category.empty()) {
            tool_json["category"] = tool.category;
        }
        if (!tool.keywords.empty()) {
            tool_json["keywords"] = tool.keywords;
        }
        tool_array.push_back(std::move(tool_json));
    }

    return {
        {"tools", tool_array}
    };
}

std::vector<local_mcp::ToolDefinition> BuildProxyTools() {
    return {
        {
            "discover_tools",
            "Retrieve the most relevant downstream device tools for the current task.",
            {
                {"type", "object"},
                {"properties", {
                    {"query", {
                        {"type", "string"}
                    }},
                    {"top_k", {
                        {"type", "integer"},
                        {"minimum", 1}
                    }},
                    {"category", {
                        {"type", "string"}
                    }}
                }},
                {"required", json::array({"query"})}
            },
            "proxy_control",
            {"discover", "retrieve", "search", "tool"}
        },
        {
            "execute_tool",
            "Execute one downstream device tool by its exact name.",
            {
                {"type", "object"},
                {"properties", {
                    {"name", {
                        {"type", "string"}
                    }},
                    {"arguments", {
                        {"type", "object"}
                    }}
                }},
                {"required", json::array({"name"})}
            },
            "proxy_control",
            {"execute", "call", "forward", "tool"}
        },
        {
            "refresh_tool_index",
            "Reload downstream tools and rebuild the semantic retrieval index.",
            {
                {"type", "object"},
                {"properties", json::object()}
            },
            "proxy_control",
            {"refresh", "index", "reload", "tool"}
        }
    };
}

std::string BuildTimestampUtc() {
    std::time_t now = std::time(nullptr);
    std::tm utc {};
#if defined(_WIN32)
    gmtime_s(&utc, &now);
#else
    gmtime_r(&now, &utc);
#endif
    char buffer[32] = {};
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &utc);
    return buffer;
}

}  // namespace

namespace local_mcp::proxy {

SemanticProxyServer::SemanticProxyServer(
    std::unique_ptr<DownstreamMcpClient> downstream_client,
    SemanticProxyServerConfig config)
    : downstream_client_(std::move(downstream_client)),
      config_(std::move(config)),
      selector_(config_.selector_config) {}

bool SemanticProxyServer::Start(std::string& error_message) {
    if (started_) {
        return true;
    }
    if (downstream_client_ == nullptr) {
        error_message = "Downstream MCP client is not configured.";
        return false;
    }
    if (!downstream_client_->Initialize(error_message)) {
        error_message = "Failed to initialize downstream MCP server: " + error_message;
        return false;
    }
    if (!RefreshToolIndex(error_message)) {
        return false;
    }
    started_ = true;
    return true;
}

mcp::McpHandleResult SemanticProxyServer::HandleJson(const json& request) {
    if (!request.is_object()) {
        return {
            true,
            MakeErrorResponse(
                json::object(),
                -32600,
                "Invalid Request: request must be a JSON object")
        };
    }

    if (!request.contains("method") || !request["method"].is_string()) {
        return {
            true,
            MakeErrorResponse(
                request,
                -32600,
                "Invalid Request: method must be a string")
        };
    }

    const std::string method = request["method"].get<std::string>();
    if (IsNotificationMethod(method)) {
        return {false, json::object()};
    }

    json response = MakeBaseResponse(request);
    if (method == "server/discover" || method == "initialize") {
        response["result"] = BuildInitializeResult();
        return {true, response};
    }
    if (method == "ping") {
        response["result"] = json::object();
        return {true, response};
    }
    if (method == "tools/list") {
        response["result"] = BuildToolsResult(BuildProxyTools());
        return {true, response};
    }
    if (method != "tools/call") {
        response["error"] = {
            {"code", -32601},
            {"message", "Method not found: " + method}
        };
        return {true, response};
    }

    if (!request.contains("params") || !request["params"].is_object()) {
        SetInvalidParams(response, "Invalid params: params must be an object");
        return {true, response};
    }

    const auto& params = request["params"];
    if (!params.contains("name") || !params["name"].is_string()) {
        SetInvalidParams(response, "Invalid params: name must be a string");
        return {true, response};
    }

    json arguments;
    if (!ExtractArguments(params, arguments, response)) {
        return {true, response};
    }

    ToolCallResult tool_result;
    std::string error_message;
    if (!HandleProxyToolCall(params["name"].get<std::string>(),
                             arguments,
                             tool_result,
                             error_message)) {
        tool_result.is_error = true;
        tool_result.text = error_message;
    }

    response["result"] = MakeToolResult(tool_result);
    return {true, response};
}

mcp::McpHandleResult SemanticProxyServer::HandleText(
    const std::string& request_text) {
    json request;
    try {
        request = json::parse(request_text);
        return HandleJson(request);
    } catch (const json::parse_error& e) {
        return {
            true,
            MakeErrorResponse(
                json::object(),
                -32700,
                std::string("Parse error: ") + e.what())
        };
    } catch (const json::exception& e) {
        return {
            true,
            MakeErrorResponse(
                request,
                -32603,
                std::string("JSON error: ") + e.what())
        };
    } catch (const std::exception& e) {
        return {
            true,
            MakeErrorResponse(
                request,
                -32603,
                std::string("Internal error: ") + e.what())
        };
    }
}

bool SemanticProxyServer::RefreshToolIndex(std::string& error_message) {
    std::vector<ToolDefinition> refreshed_tools;
    if (!downstream_client_->ListTools(refreshed_tools, error_message)) {
        error_message = "Failed to load downstream tools: " + error_message;
        return false;
    }

    downstream_tools_ = std::move(refreshed_tools);
    selector_.ResetTools(downstream_tools_);
    ++index_version_;
    refreshed_at_ = BuildTimestampUtc();
    return true;
}

bool SemanticProxyServer::HandleProxyToolCall(const std::string& name,
                                              const json& arguments,
                                              ToolCallResult& result,
                                              std::string& error_message) {
    if (name == "discover_tools") {
        return HandleDiscoverTools(arguments, result, error_message);
    }
    if (name == "execute_tool") {
        return HandleExecuteTool(arguments, result, error_message);
    }
    if (name == "refresh_tool_index") {
        return HandleRefreshToolIndex(result, error_message);
    }

    error_message = "Unknown proxy tool: " + name;
    return false;
}

bool SemanticProxyServer::HandleDiscoverTools(const json& arguments,
                                              ToolCallResult& result,
                                              std::string& error_message) {
    if (!arguments.contains("query") || !arguments["query"].is_string() ||
        arguments["query"].get<std::string>().empty()) {
        error_message = "discover_tools requires a non-empty string query.";
        return false;
    }

    int top_k = config_.top_k_default;
    if (arguments.contains("top_k")) {
        if (!arguments["top_k"].is_number_integer() ||
            arguments["top_k"].get<int>() <= 0) {
            error_message = "discover_tools top_k must be a positive integer.";
            return false;
        }
        top_k = arguments["top_k"].get<int>();
    }

    std::vector<retrieval::ToolSemanticMatch> matches;
    if (!selector_.SelectToolMatches(arguments["query"].get<std::string>(),
                                     static_cast<int>(downstream_tools_.size()),
                                     matches,
                                     error_message)) {
        return false;
    }

    const std::string category =
        arguments.contains("category") && arguments["category"].is_string()
            ? arguments["category"].get<std::string>()
            : std::string();

    json tools = json::array();
    for (const auto& match : matches) {
        if (!category.empty() && match.tool.category != category) {
            continue;
        }
        tools.push_back({
            {"name", match.tool.name},
            {"description", match.tool.description},
            {"category", match.tool.category},
            {"keywords", match.tool.keywords},
            {"score", match.score}
        });
        if (static_cast<int>(tools.size()) >= top_k) {
            break;
        }
    }

    result.text = json({
        {"tools", tools},
        {"usage_hint",
         "Use execute_tool with the exact tool name and a JSON arguments object."}
    }).dump();
    return true;
}

bool SemanticProxyServer::HandleExecuteTool(const json& arguments,
                                            ToolCallResult& result,
                                            std::string& error_message) {
    if (!arguments.contains("name") || !arguments["name"].is_string() ||
        arguments["name"].get<std::string>().empty()) {
        error_message = "execute_tool requires a non-empty string name.";
        return false;
    }

    const std::string name = arguments["name"].get<std::string>();
    const auto it = std::find_if(
        downstream_tools_.begin(),
        downstream_tools_.end(),
        [&](const ToolDefinition& tool) { return tool.name == name; });
    if (it == downstream_tools_.end()) {
        error_message = "Unknown downstream tool: " + name;
        return false;
    }

    json forwarded_arguments = json::object();
    if (arguments.contains("arguments")) {
        if (!arguments["arguments"].is_object()) {
            error_message = "execute_tool arguments must be a JSON object.";
            return false;
        }
        forwarded_arguments = arguments["arguments"];
    }

    return downstream_client_->CallTool(name, forwarded_arguments, result, error_message);
}

bool SemanticProxyServer::HandleRefreshToolIndex(ToolCallResult& result,
                                                 std::string& error_message) {
    if (!RefreshToolIndex(error_message)) {
        return false;
    }

    result.text = json({
        {"tool_count", downstream_tools_.size()},
        {"index_version", index_version_},
        {"refreshed_at", refreshed_at_}
    }).dump();
    return true;
}

}  // namespace local_mcp::proxy
