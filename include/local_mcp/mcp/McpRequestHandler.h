// MCP JSON-RPC 请求处理器的公开接口。
// 该头文件定义协议层的统一入口，负责把 initialize、tools/list、
// tools/call 等请求分发到插件注册中心，并生成标准 JSON-RPC 响应。
#ifndef LOCAL_MCP_MCP_REQUEST_HANDLER_H
#define LOCAL_MCP_MCP_REQUEST_HANDLER_H

#include <string>

#include "nlohmann/json.hpp"
#include "local_mcp/core/PluginRegistry.h"

namespace local_mcp::mcp {

struct McpHandleResult {
    bool has_response = true;
    nlohmann::json response;
};

class McpRequestHandler {
public:
    explicit McpRequestHandler(const PluginRegistry& plugin_registry);

    McpHandleResult HandleJson(const nlohmann::json& request) const;
    McpHandleResult HandleText(const std::string& request_text) const;

private:
    const PluginRegistry& plugin_registry_;
};

}  // namespace local_mcp::mcp

#endif
