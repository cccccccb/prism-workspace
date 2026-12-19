#include "gateway_types.hpp"

#include <array>

namespace prism::mcp {

namespace {

struct RpcMethodEntry {
    std::string_view name;
    McpRpcMethod method;
};

constexpr std::array<RpcMethodEntry, 9> kRpcMethods = {{
    {PRISM_MCP_METHOD_INITIALIZE, McpRpcMethod::Initialize},
    {PRISM_MCP_METHOD_INITIALIZED, McpRpcMethod::Initialized},
    {PRISM_MCP_METHOD_PING, McpRpcMethod::Ping},
    {PRISM_MCP_METHOD_TOOLS_LIST, McpRpcMethod::ToolsList},
    {PRISM_MCP_METHOD_TOOLS_CALL, McpRpcMethod::ToolsCall},
    {PRISM_MCP_METHOD_RESOURCES_LIST, McpRpcMethod::ResourcesList},
    {PRISM_MCP_METHOD_RESOURCES_READ, McpRpcMethod::ResourcesRead},
    {PRISM_MCP_METHOD_PROMPTS_LIST, McpRpcMethod::PromptsList},
    {PRISM_MCP_METHOD_PROMPTS_GET, McpRpcMethod::PromptsGet},
}};

constexpr std::array<CliOptionSpec, 12> kCliOptions = {{
    {PRISM_MCP_CLI_HELP_SHORT, CliOptionType::Help, false},
    {PRISM_MCP_CLI_HELP_LONG, CliOptionType::Help, false},
    {PRISM_MCP_CLI_RESOURCES_DIR, CliOptionType::ResourcesDir, true},
    {PRISM_MCP_CLI_PROVIDERS_DIR, CliOptionType::ProvidersDir, true},
    {PRISM_MCP_CLI_CONFIG, CliOptionType::ConfigEntry, true},
    {PRISM_MCP_CLI_ALLOW_SYSTEM_WRITE, CliOptionType::AllowSystemWrite, false},
    {PRISM_MCP_CLI_SVC_SOCKET, CliOptionType::SvcSocket, true},
    {PRISM_MCP_CLI_WM_SOCKET, CliOptionType::WmSocket, true},
    {PRISM_MCP_CLI_LAUNCH_SOCKET, CliOptionType::LaunchSocket, true},
    {PRISM_MCP_CLI_INSPECT_DIR, CliOptionType::InspectDir, true},
    {PRISM_MCP_CLI_CAPTURE_SOCKET, CliOptionType::CaptureSocket, true},
    {PRISM_MCP_CLI_APP_ID, CliOptionType::AppId, true},
}};

} // namespace

std::optional<McpRpcMethod> ParseRpcMethod(std::string_view method) noexcept
{
    for (const auto &entry : kRpcMethods) {
        if (entry.name == method) {
            return entry.method;
        }
    }

    return std::nullopt;
}

std::optional<ProviderTransportKind> ParseTransportKind(std::string_view transport) noexcept
{
    if (transport == PRISM_MCP_TRANSPORT_UDS) {
        return ProviderTransportKind::Uds;
    }
    if (transport == PRISM_MCP_TRANSPORT_PLUGIN) {
        return ProviderTransportKind::Plugin;
    }

    return std::nullopt;
}

const CliOptionSpec *FindCliOption(std::string_view flag) noexcept
{
    for (const auto &entry : kCliOptions) {
        if (entry.flag == flag) {
            return &entry;
        }
    }

    return nullptr;
}

} // namespace prism::mcp
