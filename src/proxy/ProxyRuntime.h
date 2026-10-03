#ifndef LOCAL_MCP_PROXY_PROXY_RUNTIME_H
#define LOCAL_MCP_PROXY_PROXY_RUNTIME_H

#include <memory>
#include <string>

#include "ToolSemanticSelector.h"
#include "DownstreamMcpClient.h"

namespace local_mcp::proxy {

struct ProxyServerOptions {
    bool print_version = false;
    std::string env_file = ".env.local";
    std::string downstream_transport = "stdio";
    std::string downstream_stdio_path;
    std::string downstream_http_url;
    std::string embedding_base_url;
    std::string embedding_api_key;
    std::string embedding_model;
    std::string embedding_cache;
    int top_k_default = 5;
};

bool ParseProxyServerOptions(int argc,
                             char** argv,
                             ProxyServerOptions& options,
                             std::string& error_message);

std::unique_ptr<DownstreamMcpClient> CreateDownstreamMcpClient(
    const ProxyServerOptions& options,
    std::string& error_message);

retrieval::ToolSemanticSelectorConfig BuildSelectorConfig(
    const ProxyServerOptions& options);

std::string GetProxyVersionString();

}  // namespace local_mcp::proxy

#endif
