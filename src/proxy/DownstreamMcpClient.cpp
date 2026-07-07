#include "DownstreamMcpClient.h"

#include <cctype>
#include <exception>
#include <sstream>
#include <utility>

#include "cpp-httplib/httplib.h"

#include "McpClientInternal.h"

using json = nlohmann::json;

namespace local_mcp::proxy {
namespace {

bool ParseHttpUrl(const std::string& url,
                  std::string& host,
                  int& port,
                  std::string& path,
                  std::string& error_message) {
    constexpr char kHttpPrefix[] = "http://";
    if (url.rfind(kHttpPrefix, 0) != 0) {
        error_message =
            "Only http:// downstream URLs are supported: " + url;
        return false;
    }

    const std::string remainder = url.substr(sizeof(kHttpPrefix) - 1U);
    const size_t slash = remainder.find('/');
    const std::string host_port = slash == std::string::npos
        ? remainder
        : remainder.substr(0, slash);
    path = slash == std::string::npos ? "/mcp" : remainder.substr(slash);
    if (host_port.empty()) {
        error_message = "Downstream HTTP URL is missing host: " + url;
        return false;
    }

    const size_t colon = host_port.rfind(':');
    if (colon == std::string::npos) {
        host = host_port;
        port = 80;
        return true;
    }

    host = host_port.substr(0, colon);
    if (host.empty()) {
        error_message = "Downstream HTTP URL is missing host: " + url;
        return false;
    }

    const std::string port_text = host_port.substr(colon + 1U);
    if (port_text.empty()) {
        error_message = "Downstream HTTP URL is missing port: " + url;
        return false;
    }
    for (char ch : port_text) {
        if (!std::isdigit(static_cast<unsigned char>(ch))) {
            error_message =
                "Downstream HTTP URL contains an invalid port: " + url;
            return false;
        }
    }

    try {
        port = std::stoi(port_text);
    } catch (const std::exception&) {
        error_message = "Downstream HTTP URL contains an invalid port: " + url;
        return false;
    }
    if (port <= 0 || port > 65535) {
        error_message = "Downstream HTTP URL port is out of range: " + url;
        return false;
    }
    return true;
}

}  // namespace

StdioDownstreamClient::StdioDownstreamClient(
    std::string server_executable,
    std::vector<std::string> server_arguments)
    : client_(std::move(server_executable), std::move(server_arguments)) {}

bool StdioDownstreamClient::Initialize(std::string& error_message) {
    return client_.Initialize(error_message);
}

bool StdioDownstreamClient::ListTools(std::vector<ToolDefinition>& tools,
                                      std::string& error_message) {
    return client_.ListTools(tools, error_message);
}

bool StdioDownstreamClient::CallTool(const std::string& name,
                                     const json& arguments,
                                     ToolCallResult& result,
                                     std::string& error_message) {
    return client_.CallTool(name, arguments, result, error_message);
}

HttpDownstreamClient::HttpDownstreamClient(std::string server_url)
    : server_url_(std::move(server_url)) {}

bool HttpDownstreamClient::Initialize(std::string& error_message) {
    json response;
    if (!SendRequest(
            {
                {"jsonrpc", "2.0"},
                {"id", next_request_id_++},
                {"method", "initialize"}
            },
            response,
            error_message)) {
        return false;
    }

    return !detail::ParseJsonRpcError(response, error_message);
}

bool HttpDownstreamClient::ListTools(std::vector<ToolDefinition>& tools,
                                     std::string& error_message) {
    json response;
    if (!SendRequest(
            {
                {"jsonrpc", "2.0"},
                {"id", next_request_id_++},
                {"method", "tools/list"}
            },
            response,
            error_message)) {
        return false;
    }
    return detail::ParseToolDefinitions(response, tools, error_message);
}

bool HttpDownstreamClient::CallTool(const std::string& name,
                                    const json& arguments,
                                    ToolCallResult& result,
                                    std::string& error_message) {
    json response;
    if (!SendRequest(
            {
                {"jsonrpc", "2.0"},
                {"id", next_request_id_++},
                {"method", "tools/call"},
                {"params", {
                    {"name", name},
                    {"arguments", arguments}
                }}
            },
            response,
            error_message)) {
        return false;
    }
    return detail::ParseToolResultObject(response, result, error_message);
}

bool HttpDownstreamClient::SendRequest(const json& request,
                                       json& response,
                                       std::string& error_message) {
    if (!parsed_) {
        if (!ParseHttpUrl(server_url_, host_, port_, path_, error_message)) {
            return false;
        }
        parsed_ = true;
    }

    httplib::Client client(host_, port_);
    client.set_connection_timeout(2, 0);
    client.set_read_timeout(30, 0);
    client.set_write_timeout(30, 0);

    const auto result = client.Post(
        path_.c_str(),
        request.dump(),
        "application/json; charset=utf-8");
    if (!result) {
        error_message =
            "Downstream HTTP request failed for " + server_url_ + ".";
        return false;
    }

    try {
        response = json::parse(result->body);
    } catch (const json::exception& e) {
        error_message =
            std::string("Downstream HTTP server returned invalid JSON: ") +
            e.what();
        return false;
    }

    if (result->status < 200 || result->status >= 300) {
        std::ostringstream oss;
        oss << "Downstream HTTP server returned status " << result->status << ".";
        error_message = oss.str();
        return false;
    }
    return true;
}

}  // namespace local_mcp::proxy
