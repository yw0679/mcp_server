// MCP JSON-RPC 请求处理器实现。
// 该文件负责处理 initialize、ping、tools/list、tools/call 等协议方法，
// 并把工具调用结果统一包装成 MCP 约定的文本内容响应。
#include "local_mcp/mcp/McpRequestHandler.h"

#include <string>

using json = nlohmann::json;

namespace {

constexpr char kProtocolVersion[] = "2024-11-05";
constexpr char kServerName[] = "local_mcp";
constexpr char kServerVersion[] = "2.0.0";

// 生成 JSON-RPC 响应骨架，并在请求带 id 时原样回填。
json MakeBaseResponse(const json& request) {
    json response = {
        {"jsonrpc", "2.0"}
    };
    if (request.is_object() && request.contains("id")) {
        response["id"] = request["id"];
    }
    return response;
}

// 生成标准 JSON-RPC error 对象，供解析失败和内部错误统一复用。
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

// 把工具执行结果包装成 MCP 约定的文本内容数组格式。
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

// 在现有响应对象上写入 invalid params 错误信息。
void SetInvalidParams(json& response, const std::string& message) {
    response["error"] = {
        {"code", -32602},
        {"message", message}
    };
}

// 判断方法名是否属于无需返回响应的通知类调用。
bool IsNotificationMethod(const std::string& method) {
    return method.rfind("notifications/", 0) == 0;
}

// 从 tools/call 参数中提取 arguments 字段，并校验类型是否正确。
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

// 构造 initialize 请求的固定能力声明结果。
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

json BuildServerDiscoverResult() {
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

// 把已注册工具列表转换成 MCP tools/list 返回结构。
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

}  // namespace

namespace local_mcp::mcp {

// 绑定插件注册中心，供后续协议请求按工具名分发。
McpRequestHandler::McpRequestHandler(const PluginRegistry& plugin_registry)
    : plugin_registry_(plugin_registry) {}

// 处理单个 JSON-RPC 请求对象，并按方法名构造对应响应。
McpHandleResult McpRequestHandler::HandleJson(const json& request) const {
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
    if (method == "server/discover") {
        response["result"] = BuildServerDiscoverResult();
        return {true, response};
    }
    if (method == "initialize") {
        response["result"] = BuildInitializeResult();
        return {true, response};
    }
    if (method == "ping") {
        response["result"] = json::object();
        return {true, response};
    }
    if (method == "tools/list") {
        response["result"] = BuildToolsResult(plugin_registry_.ListTools());
        return {true, response};
    }

    if (method == "tools/call") {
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
        if (!plugin_registry_.CallTool(params["name"].get<std::string>(),
                                       arguments,
                                       tool_result,
                                       error_message)) {
            tool_result.is_error = true;
            tool_result.text = error_message;
        }

        response["result"] = MakeToolResult(tool_result);
        return {true, response};
    }

    response["error"] = {
        {"code", -32601},
        {"message", "Method not found: " + method}
    };
    return {true, response};
}

// 解析文本形式的 JSON 请求，并把语法或运行时异常转成标准错误响应。
McpHandleResult McpRequestHandler::HandleText(const std::string& request_text) const {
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

}  // namespace local_mcp::mcp
