#include "mcp_server.hpp"

#include <iostream>
#include <string>
#include <string_view>

namespace {

void PrintUsage()
{
    std::cerr << "Usage: " << PRISM_MCP_SERVER_NAME << " [options]\n"
              << "  " << PRISM_MCP_CLI_RESOURCES_DIR
              << " <dir>     Override gateway resources directory\n"
              << "  " << PRISM_MCP_CLI_PROVIDERS_DIR
              << " <dir>     Override MCP providers directory\n"
              << "  " << PRISM_MCP_CLI_CONFIG
              << " <k=v>             Pass generic key=value runtime config to providers\n"
              << "  " << PRISM_MCP_CLI_SVC_SOCKET
              << " <path>        Set runtime config 'svc_socket'\n"
              << "  " << PRISM_MCP_CLI_WM_SOCKET
              << " <path>         Set runtime config 'wm_socket'\n"
              << "  " << PRISM_MCP_CLI_LAUNCH_SOCKET
              << " <path>     Set runtime config 'launch_socket'\n"
              << "  " << PRISM_MCP_CLI_INSPECT_DIR
              << " <dir>        Set runtime config 'inspect_dir'\n"
              << "  " << PRISM_MCP_CLI_CAPTURE_SOCKET
              << " <path>    Set runtime config 'capture_socket'\n"
              << "  " << PRISM_MCP_CLI_APP_ID << " <id>              Set runtime config 'app_id'\n"
              << "  " << PRISM_MCP_CLI_ALLOW_SYSTEM_WRITE
              << "       Set runtime config 'allow_system_write=true'\n"
              << "  " << PRISM_MCP_CLI_HELP_SHORT << ", " << PRISM_MCP_CLI_HELP_LONG
              << "                 Show this help\n";
}

bool ApplyConfigEntry(std::string_view entry, nlohmann::json &runtime_config)
{
    const std::size_t eq = entry.find('=');
    if (eq == std::string_view::npos || eq == 0U) {
        return false;
    }

    const std::string key(entry.substr(0, eq));
    const std::string value(entry.substr(eq + 1U));
    runtime_config[key] = value;
    return true;
}

} // namespace

int main(int argc, char **argv)
{
    prism::mcp::GatewayConfig config;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        const auto *spec = prism::mcp::FindCliOption(arg);
        if (!spec) {
            std::cerr << PRISM_MCP_SERVER_NAME << ": unknown option '" << arg << "'\n";
            return 2;
        }

        if (spec->type == prism::mcp::CliOptionType::Help) {
            PrintUsage();
            return 0;
        }

        if (spec->type == prism::mcp::CliOptionType::AllowSystemWrite) {
            config.runtime_config[std::string(prism::mcp::kConfigKeyAllowSystemWrite)] = true;
            continue;
        }

        if (i + 1 >= argc) {
            std::cerr << PRISM_MCP_SERVER_NAME << ": option '" << arg << "' requires a value\n";
            return 2;
        }

        const std::string_view value(argv[++i]);
        switch (spec->type) {
        case prism::mcp::CliOptionType::ResourcesDir:
            config.resources_dir = value;
            break;
        case prism::mcp::CliOptionType::ProvidersDir:
            config.providers_dir = value;
            break;
        case prism::mcp::CliOptionType::ConfigEntry:
            if (!ApplyConfigEntry(value, config.runtime_config)) {
                std::cerr << PRISM_MCP_SERVER_NAME << ": invalid --config entry '" << value
                          << "' (expected key=value)\n";
                return 2;
            }
            break;
        case prism::mcp::CliOptionType::SvcSocket:
            config.runtime_config[std::string(prism::mcp::kConfigKeySvcSocket)] =
                std::string(value);
            break;
        case prism::mcp::CliOptionType::WmSocket:
            config.runtime_config[std::string(prism::mcp::kConfigKeyWmSocket)] = std::string(value);
            break;
        case prism::mcp::CliOptionType::LaunchSocket:
            config.runtime_config[std::string(prism::mcp::kConfigKeyLaunchSocket)] =
                std::string(value);
            break;
        case prism::mcp::CliOptionType::InspectDir:
            config.runtime_config[std::string(prism::mcp::kConfigKeyInspectDir)] =
                std::string(value);
            break;
        case prism::mcp::CliOptionType::CaptureSocket:
            config.runtime_config[std::string(prism::mcp::kConfigKeyCaptureSocket)] =
                std::string(value);
            break;
        case prism::mcp::CliOptionType::AppId:
            config.runtime_config[std::string(prism::mcp::kConfigKeyAppId)] = std::string(value);
            break;
        case prism::mcp::CliOptionType::Help:
        case prism::mcp::CliOptionType::AllowSystemWrite:
            break;
        }
    }

    prism::mcp::McpServer server(std::move(config));
    return server.RunStdio();
}
