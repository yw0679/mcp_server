// MCP client 抽象与传输实现声明。
// 该头文件定义统一的 MCP 调用接口，以及 stdio / HTTP 两种客户端类型，
// 供 chat CLI 以同一套 API 驱动不同 transport 的本地 MCP 服务。
#ifndef LOCAL_MCP_CLIENT_MCP_CLIENT_H
#define LOCAL_MCP_CLIENT_MCP_CLIENT_H

#include <memory>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"
#include "local_mcp/core/ToolPlugin.h"

namespace local_mcp {

struct McpServerLaunchOptions {
    bool add_test_tools = true;
};

class McpClient {
public:
    virtual ~McpClient() = default;

    virtual bool Initialize(std::string& error_message) = 0;
    virtual bool ListTools(std::vector<ToolDefinition>& tools,
                           std::string& error_message) = 0;
    virtual bool CallTool(const std::string& name,
                          const nlohmann::json& arguments,
                          ToolCallResult& result,
                          std::string& error_message) = 0;
};

class StdioMcpClient : public McpClient {
public:
    explicit StdioMcpClient(std::string server_executable,
                            std::vector<std::string> server_arguments = {});
    ~StdioMcpClient() override;

    bool Initialize(std::string& error_message) override;
    bool ListTools(std::vector<ToolDefinition>& tools,
                   std::string& error_message) override;
    bool CallTool(const std::string& name,
                  const nlohmann::json& arguments,
                  ToolCallResult& result,
                  std::string& error_message) override;

private:
    bool EnsureStarted(std::string& error_message);
    bool SendRequest(const nlohmann::json& request,
                     nlohmann::json& response,
                     std::string& error_message);
    void Shutdown();

    std::string server_executable_;
    std::vector<std::string> server_arguments_;
    int next_request_id_ = 1;
    int write_fd_ = -1;
    int read_fd_ = -1;
    int child_pid_ = -1;
};

class HttpMcpClient : public McpClient {
public:
    explicit HttpMcpClient(std::string server_executable,
                           std::vector<std::string> server_arguments = {});
    ~HttpMcpClient() override;

    bool Initialize(std::string& error_message) override;
    bool ListTools(std::vector<ToolDefinition>& tools,
                   std::string& error_message) override;
    bool CallTool(const std::string& name,
                  const nlohmann::json& arguments,
                  ToolCallResult& result,
                  std::string& error_message) override;

private:
    bool EnsureStarted(std::string& error_message);
    bool SendRequest(const nlohmann::json& request,
                     nlohmann::json& response,
                     std::string& error_message);
    void Shutdown();

    std::string server_executable_;
    std::vector<std::string> server_arguments_;
    std::string host_ = "127.0.0.1";
    int port_ = 0;
    int next_request_id_ = 1;
    int child_pid_ = -1;
};

class TcpMcpClient : public McpClient {
public:
    explicit TcpMcpClient(std::string server_executable,
                          std::vector<std::string> server_arguments = {});
    ~TcpMcpClient() override;

    bool Initialize(std::string& error_message) override;
    bool ListTools(std::vector<ToolDefinition>& tools,
                   std::string& error_message) override;
    bool CallTool(const std::string& name,
                  const nlohmann::json& arguments,
                  ToolCallResult& result,
                  std::string& error_message) override;

private:
    bool EnsureStarted(std::string& error_message);
    bool EnsureConnected(std::string& error_message);
    bool SendRequest(const nlohmann::json& request,
                     nlohmann::json& response,
                     std::string& error_message);
    bool ReadResponseFrame(nlohmann::json& response,
                           std::string& error_message);
    void Shutdown();

    std::string server_executable_;
    std::vector<std::string> server_arguments_;
    std::string host_ = "127.0.0.1";
    int port_ = 0;
    int next_request_id_ = 1;
    int socket_fd_ = -1;
    std::string read_buffer_;
    int child_pid_ = -1;
};

std::unique_ptr<McpClient> CreateMcpClient(const std::string& transport,
                                           const std::string& executable_dir,
                                           const McpServerLaunchOptions& server_options,
                                           std::string& error_message);

}  // namespace local_mcp

#endif
