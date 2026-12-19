#pragma once

#include "gateway_manifest.hpp"
#include "gateway_types.hpp"

#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace prism::mcp {

class IMcpProvider {
public:
    virtual ~IMcpProvider() = default;

    virtual std::string_view Id() const noexcept = 0;
    virtual bool SupportsOverview() const noexcept = 0;
    virtual int OverviewOrder() const noexcept = 0;
    virtual ProviderInvokeReplyDto Invoke(std::string_view tool_name,
                                          const nlohmann::json &arguments) = 0;
    virtual ProviderOverviewReplyDto Overview() = 0;
};

class GatewayRouter {
public:
    GatewayRouter(const GatewayManifest &manifest, const nlohmann::json &runtime_config);
    ~GatewayRouter();

    GatewayRouter(const GatewayRouter &) = delete;
    GatewayRouter &operator=(const GatewayRouter &) = delete;

    McpToolResult Execute(std::string_view tool_name, const nlohmann::json &arguments);

private:
    McpToolResult ExecuteReadGuide(const nlohmann::json &arguments);
    McpToolResult ExecuteOverview();
    McpToolResult FormatProviderReply(std::string_view tool_name, const ToolSpecDto *spec,
                                      ProviderInvokeReplyDto &&raw);
    McpToolResult BuildError(std::string_view action, std::string_view code, std::string detail,
                             TemplateVars vars = {}, std::string fallback_hint = {},
                             bool fallback_recoverable = true) const;

    const GatewayManifest &manifest_;
    std::string agent_app_id_;
    std::vector<std::unique_ptr<IMcpProvider>> providers_;
    std::unordered_map<std::string, IMcpProvider *> provider_by_id_;
};

} // namespace prism::mcp
