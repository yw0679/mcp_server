#include <iostream>
#include <string>

#include "ProxyRuntime.h"
#include "SemanticProxyServer.h"

int main(int argc, char** argv) {
    local_mcp::proxy::ProxyServerOptions options;
    std::string error_message;
    if (!local_mcp::proxy::ParseProxyServerOptions(
            argc, argv, options, error_message)) {
        std::cerr << error_message << "\n";
        return 1;
    }

    if (options.print_version) {
        std::cout << local_mcp::proxy::GetProxyVersionString() << "\n";
        return 0;
    }

    auto downstream_client =
        local_mcp::proxy::CreateDownstreamMcpClient(options, error_message);
    if (downstream_client == nullptr) {
        std::cerr << error_message << "\n";
        return 1;
    }

    local_mcp::proxy::SemanticProxyServer server(
        std::move(downstream_client),
        {
            local_mcp::proxy::BuildSelectorConfig(options),
            options.top_k_default
        });
    if (!server.Start(error_message)) {
        std::cerr << error_message << "\n";
        return 1;
    }

    std::ios_base::sync_with_stdio(false);
    std::cin.tie(nullptr);

    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty()) {
            continue;
        }

        const auto result = server.HandleText(line);
        if (!result.has_response) {
            continue;
        }

        std::cout << result.response.dump() << "\n" << std::flush;
    }

    return 0;
}
