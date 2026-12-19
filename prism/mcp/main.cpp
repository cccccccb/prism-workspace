#include "mcp_protocol.hpp"

#include <iostream>
#include <string_view>

namespace {

static void PrintUsage()
{
    std::cerr << "Usage: " << PRISM_MCP_SERVER_NAME << " [options]\n"
              << "  " << PRISM_MCP_CLI_SVC_SOCKET
              << " <path>      Override prismd UDS socket path\n"
              << "  " << PRISM_MCP_CLI_WM_SOCKET
              << " <path>       Override prism-wm IPC socket path\n"
              << "  " << PRISM_MCP_CLI_LAUNCH_SOCKET
              << " <path>   Override prism-launcher socket path\n"
              << "  " << PRISM_MCP_CLI_INSPECT_DIR
              << " <dir>      Override prism-app-host inspect socket directory\n"
              << "  " << PRISM_MCP_CLI_CAPTURE_SOCKET
              << " <path>  Override prism-captured UDS socket path\n"
              << "  " << PRISM_MCP_CLI_RESOURCES_DIR
              << " <dir>    Override external MCP docs/catalog directory\n"
              << "  " << PRISM_MCP_CLI_APP_ID
              << " <id>            Broker identity (default: " << PRISM_MCP_DEFAULT_APP_ID << ")\n"
              << "  " << PRISM_MCP_CLI_ALLOW_SYSTEM_WRITE
              << "     Opt in to system.settings.write capability\n"
              << "  " << PRISM_MCP_CLI_HELP_SHORT << ", " << PRISM_MCP_CLI_HELP_LONG
              << "               Show this help\n";
}

} // namespace

int main(int argc, char **argv)
{
    prism::mcp::McpConfig config;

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
            config.allow_system_write = true;
            continue;
        }

        if (i + 1 >= argc) {
            std::cerr << PRISM_MCP_SERVER_NAME << ": option '" << arg << "' requires a value\n";
            return 2;
        }

        const std::string_view value(argv[++i]);
        switch (spec->type) {
        case prism::mcp::CliOptionType::SvcSocket:
            config.svc_socket = value;
            break;
        case prism::mcp::CliOptionType::WmSocket:
            config.wm_socket = std::string(value);
            break;
        case prism::mcp::CliOptionType::LaunchSocket:
            config.launch_socket = std::string(value);
            break;
        case prism::mcp::CliOptionType::InspectDir:
            config.inspect_dir = value;
            break;
        case prism::mcp::CliOptionType::CaptureSocket:
            config.capture_socket = value;
            break;
        case prism::mcp::CliOptionType::ResourcesDir:
            config.resources_dir = value;
            break;
        case prism::mcp::CliOptionType::AppId:
            config.app_id = std::string(value);
            break;
        case prism::mcp::CliOptionType::Help:
        case prism::mcp::CliOptionType::AllowSystemWrite:
            break;
        }
    }

    prism::mcp::McpServer server(std::move(config));
    return server.RunStdio();
}
