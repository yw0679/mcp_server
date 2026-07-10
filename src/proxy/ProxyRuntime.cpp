#include "ProxyRuntime.h"

#include <cctype>
#include <cstdlib>
#include <fstream>
#include <filesystem>
#include <limits>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "local_mcp/core/DynamicToolPluginLoader.h"

namespace fs = std::filesystem;

namespace local_mcp::proxy {
namespace {

constexpr char kEnvFileEnv[] = "LOCAL_MCP_PROXY_ENV_FILE";
constexpr char kDownstreamTransportEnv[] =
    "LOCAL_MCP_PROXY_DOWNSTREAM_TRANSPORT";
constexpr char kDownstreamStdioPathEnv[] =
    "LOCAL_MCP_PROXY_DOWNSTREAM_STDIO_PATH";
constexpr char kDownstreamHttpUrlEnv[] =
    "LOCAL_MCP_PROXY_DOWNSTREAM_HTTP_URL";
constexpr char kEmbeddingBaseUrlEnv[] =
    "LOCAL_MCP_PROXY_EMBEDDING_BASE_URL";
constexpr char kEmbeddingApiKeyEnv[] =
    "LOCAL_MCP_PROXY_EMBEDDING_API_KEY";
constexpr char kEmbeddingModelEnv[] =
    "LOCAL_MCP_PROXY_EMBEDDING_MODEL";
constexpr char kEmbeddingCacheEnv[] =
    "LOCAL_MCP_PROXY_EMBEDDING_CACHE";
constexpr char kTopKDefaultEnv[] = "LOCAL_MCP_PROXY_TOP_K_DEFAULT";
constexpr char kLegacyLlmBaseUrlEnv[] = "LOCAL_MCP_LLM_BASE_URL";
constexpr char kLegacyLlmApiKeyEnv[] = "LOCAL_MCP_LLM_API_KEY";
constexpr char kLegacyLlmModelEnv[] = "LOCAL_MCP_LLM_MODEL";
constexpr char kLegacyLlmEmbeddingModelEnv[] = "LOCAL_MCP_LLM_EMBEDDING_MODEL";

std::string Trim(std::string value) {
    const auto is_space = [](unsigned char ch) {
        return std::isspace(ch) != 0;
    };

    while (!value.empty() &&
           is_space(static_cast<unsigned char>(value.front()))) {
        value.erase(value.begin());
    }
    while (!value.empty() &&
           is_space(static_cast<unsigned char>(value.back()))) {
        value.pop_back();
    }
    return value;
}

std::string GetEnvOrEmpty(const char* name) {
    const char* value = std::getenv(name);
    if (value == nullptr) {
        return {};
    }
    return value;
}

std::string StripOptionalQuotes(std::string value) {
    if (value.size() < 2U) {
        return value;
    }
    const char first = value.front();
    const char last = value.back();
    if ((first == '"' && last == '"') ||
        (first == '\'' && last == '\'')) {
        return value.substr(1, value.size() - 2U);
    }
    return value;
}

std::map<std::string, std::string> LoadEnvFile(const std::string& path) {
    std::map<std::string, std::string> values;
    if (path.empty()) {
        return values;
    }

    std::ifstream input(path);
    if (!input.is_open()) {
        return values;
    }

    std::string line;
    while (std::getline(input, line)) {
        line = Trim(line);
        if (line.empty() || line[0] == '#') {
            continue;
        }
        if (line.rfind("export ", 0) == 0) {
            line = Trim(line.substr(std::string("export ").size()));
        }

        const size_t equal = line.find('=');
        if (equal == std::string::npos || equal == 0U) {
            continue;
        }

        const std::string key = Trim(line.substr(0, equal));
        std::string value = Trim(line.substr(equal + 1U));
        if (key.empty()) {
            continue;
        }
        values[key] = StripOptionalQuotes(value);
    }

    return values;
}

std::string GetEnvWithFallback(
    const std::map<std::string, std::string>& env_file_values,
    std::initializer_list<const char*> names) {
    for (const char* name : names) {
        const std::string process_value = GetEnvOrEmpty(name);
        if (!process_value.empty()) {
            return process_value;
        }
    }

    for (const char* name : names) {
        const auto it = env_file_values.find(name);
        if (it != env_file_values.end() && !it->second.empty()) {
            return it->second;
        }
    }

    return {};
}

bool ParsePositiveInteger(const std::string& text,
                          int& value,
                          std::string& error_message) {
    if (text.empty()) {
        error_message = "Expected a positive integer value.";
        return false;
    }

    char* end = nullptr;
    const long parsed = std::strtol(text.c_str(), &end, 10);
    if (end == text.c_str() || *end != '\0' || parsed <= 0 ||
        parsed > std::numeric_limits<int>::max()) {
        error_message = "Invalid positive integer value: " + text;
        return false;
    }

    value = static_cast<int>(parsed);
    return true;
}

std::string ResolveDefaultDownstreamStdioPath() {
    fs::path executable_dir;
    std::string error_message;
    if (!ResolveExecutableDir(executable_dir, error_message)) {
        return {};
    }

    const std::vector<fs::path> candidates = {
        executable_dir / "local_mcp_server_stdio",
        executable_dir.parent_path() / "server_stdio" / "local_mcp_server_stdio"
    };
    for (const auto& candidate : candidates) {
        if (fs::exists(candidate)) {
            return candidate.string();
        }
    }
    return {};
}

bool ValidateProxyServerOptions(ProxyServerOptions& options,
                                std::string& error_message) {
    if (options.downstream_transport != "stdio" &&
        options.downstream_transport != "http") {
        error_message =
            "Invalid downstream transport: " + options.downstream_transport;
        return false;
    }

    if (options.top_k_default <= 0) {
        error_message = "top_k_default must be greater than zero.";
        return false;
    }

    if (options.downstream_transport == "stdio") {
        if (options.downstream_stdio_path.empty()) {
            options.downstream_stdio_path = ResolveDefaultDownstreamStdioPath();
        }
        if (options.downstream_stdio_path.empty()) {
            error_message =
                "Missing downstream stdio server path. Use --downstream-stdio-path.";
            return false;
        }
        return true;
    }

    if (options.downstream_http_url.empty()) {
        error_message =
            "Missing downstream HTTP URL. Use --downstream-http-url.";
        return false;
    }
    return true;
}

}  // namespace

bool ParseProxyServerOptions(int argc,
                             char** argv,
                             ProxyServerOptions& options,
                             std::string& error_message) {
    options = ProxyServerOptions{};
    const std::string configured_env_file = GetEnvOrEmpty(kEnvFileEnv);
    if (!configured_env_file.empty()) {
        options.env_file = configured_env_file;
    }

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg.rfind("--env-file=", 0) == 0) {
            options.env_file = arg.substr(std::string("--env-file=").size());
        }
    }

    const auto env_file_values = LoadEnvFile(options.env_file);
    options.downstream_transport =
        GetEnvWithFallback(env_file_values, {kDownstreamTransportEnv}).empty()
            ? options.downstream_transport
            : GetEnvWithFallback(env_file_values, {kDownstreamTransportEnv});
    options.downstream_stdio_path =
        GetEnvWithFallback(env_file_values, {kDownstreamStdioPathEnv});
    options.downstream_http_url =
        GetEnvWithFallback(env_file_values, {kDownstreamHttpUrlEnv});
    options.embedding_base_url =
        GetEnvWithFallback(env_file_values,
                           {kEmbeddingBaseUrlEnv, kLegacyLlmBaseUrlEnv});
    options.embedding_api_key =
        GetEnvWithFallback(env_file_values,
                           {kEmbeddingApiKeyEnv, kLegacyLlmApiKeyEnv});
    options.embedding_model =
        GetEnvWithFallback(env_file_values,
                           {kEmbeddingModelEnv,
                            kLegacyLlmEmbeddingModelEnv,
                            kLegacyLlmModelEnv});
    options.embedding_cache =
        GetEnvWithFallback(env_file_values, {kEmbeddingCacheEnv});

    const std::string top_k_env =
        GetEnvWithFallback(env_file_values, {kTopKDefaultEnv});
    if (!top_k_env.empty() &&
        !ParsePositiveInteger(top_k_env, options.top_k_default, error_message)) {
        return false;
    }

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--version") {
            options.print_version = true;
            continue;
        }
        if (arg.rfind("--env-file=", 0) == 0) {
            continue;
        }
        if (arg.rfind("--downstream-transport=", 0) == 0) {
            options.downstream_transport =
                arg.substr(std::string("--downstream-transport=").size());
            continue;
        }
        if (arg.rfind("--downstream-stdio-path=", 0) == 0) {
            options.downstream_stdio_path =
                arg.substr(std::string("--downstream-stdio-path=").size());
            continue;
        }
        if (arg.rfind("--downstream-http-url=", 0) == 0) {
            options.downstream_http_url =
                arg.substr(std::string("--downstream-http-url=").size());
            continue;
        }
        if (arg.rfind("--embedding-base-url=", 0) == 0) {
            options.embedding_base_url =
                arg.substr(std::string("--embedding-base-url=").size());
            continue;
        }
        if (arg.rfind("--embedding-api-key=", 0) == 0) {
            options.embedding_api_key =
                arg.substr(std::string("--embedding-api-key=").size());
            continue;
        }
        if (arg.rfind("--embedding-model=", 0) == 0) {
            options.embedding_model =
                arg.substr(std::string("--embedding-model=").size());
            continue;
        }
        if (arg.rfind("--embedding-cache=", 0) == 0) {
            options.embedding_cache =
                arg.substr(std::string("--embedding-cache=").size());
            continue;
        }
        if (arg.rfind("--top-k-default=", 0) == 0) {
            if (!ParsePositiveInteger(
                    arg.substr(std::string("--top-k-default=").size()),
                    options.top_k_default,
                    error_message)) {
                return false;
            }
            continue;
        }

        error_message = "Unknown argument: " + arg;
        return false;
    }

    return ValidateProxyServerOptions(options, error_message);
}

std::unique_ptr<DownstreamMcpClient> CreateDownstreamMcpClient(
    const ProxyServerOptions& options,
    std::string& error_message) {
    error_message.clear();
    if (options.downstream_transport == "stdio") {
        return std::make_unique<StdioDownstreamClient>(
            options.downstream_stdio_path);
    }

    if (options.downstream_transport == "http") {
        return std::make_unique<HttpDownstreamClient>(
            options.downstream_http_url);
    }

    error_message = "Unsupported downstream transport: " + options.downstream_transport;
    return nullptr;
}

retrieval::ToolSemanticSelectorConfig BuildSelectorConfig(
    const ProxyServerOptions& options) {
    return {
        options.embedding_base_url,
        options.embedding_api_key,
        options.embedding_model,
        options.embedding_cache
    };
}

std::string GetProxyVersionString() {
    std::ostringstream oss;
    oss << "local_mcp semantic_proxy " << LOCAL_MCP_VERSION;
    return oss.str();
}

}  // namespace local_mcp::proxy
