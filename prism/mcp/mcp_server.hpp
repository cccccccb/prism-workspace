#pragma once

#include "gateway_manifest.hpp"
#include "gateway_types.hpp"
#include "provider_host.hpp"

#include <optional>

namespace prism::mcp {

class McpServer {
public:
    explicit McpServer(GatewayConfig config);

    int RunStdio();
    std::optional<nlohmann::json> HandleMessage(const nlohmann::json &request);

private:
    nlohmann::json HandleInitialize(const nlohmann::json &params);
    nlohmann::json HandlePing(const nlohmann::json &params);
    nlohmann::json HandleToolsList(const nlohmann::json &params);
    nlohmann::json HandleToolsCall(const nlohmann::json &params);
    nlohmann::json HandleResourcesList(const nlohmann::json &params);
    nlohmann::json HandleResourcesRead(const nlohmann::json &params);
    nlohmann::json HandlePromptsList(const nlohmann::json &params);
    nlohmann::json HandlePromptsGet(const nlohmann::json &params);

    GatewayManifest manifest_;
    GatewayRouter router_;
};

} // namespace prism::mcp
