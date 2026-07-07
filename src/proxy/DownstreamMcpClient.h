#ifndef LOCAL_MCP_PROXY_DOWNSTREAM_MCP_CLIENT_H
#define LOCAL_MCP_PROXY_DOWNSTREAM_MCP_CLIENT_H

#include <memory>
#include <string>
#include <vector>

#include "local_mcp/client/McpClient.h"
#include "local_mcp/core/ToolPlugin.h"

namespace local_mcp::proxy {

class DownstreamMcpClient {
public:
    virtual ~DownstreamMcpClient() = default;

    virtual bool Initialize(std::string& error_message) = 0;
    virtual bool ListTools(std::vector<ToolDefinition>& tools,
                           std::string& error_message) = 0;
    virtual bool CallTool(const std::string& name,
                          const nlohmann::json& arguments,
                          ToolCallResult& result,
                          std::string& error_message) = 0;
};

class StdioDownstreamClient : public DownstreamMcpClient {
public:
    explicit StdioDownstreamClient(std::string server_executable,
                                   std::vector<std::string> server_arguments = {});

    bool Initialize(std::string& error_message) override;
    bool ListTools(std::vector<ToolDefinition>& tools,
                   std::string& error_message) override;
    bool CallTool(const std::string& name,
                  const nlohmann::json& arguments,
                  ToolCallResult& result,
                  std::string& error_message) override;

private:
    StdioMcpClient client_;
};

class HttpDownstreamClient : public DownstreamMcpClient {
public:
    explicit HttpDownstreamClient(std::string server_url);

    bool Initialize(std::string& error_message) override;
    bool ListTools(std::vector<ToolDefinition>& tools,
                   std::string& error_message) override;
    bool CallTool(const std::string& name,
                  const nlohmann::json& arguments,
                  ToolCallResult& result,
                  std::string& error_message) override;

private:
    bool SendRequest(const nlohmann::json& request,
                     nlohmann::json& response,
                     std::string& error_message);

    std::string server_url_;
    std::string host_;
    std::string path_;
    int port_ = 80;
    int next_request_id_ = 1;
    bool parsed_ = false;
};

}  // namespace local_mcp::proxy

#endif
