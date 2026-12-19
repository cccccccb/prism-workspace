#include "input_server_p.hpp"

#include <atomic>
#include <csignal>
#include <iostream>
#include <string>
#include <string_view>

namespace {

constexpr std::string_view kOptSocket = "--socket";
constexpr std::string_view kOptWaylandDisplay = "--wayland-display";
constexpr std::string_view kOptHelpShort = "-h";
constexpr std::string_view kOptHelpLong = "--help";

std::atomic<bool> g_stop_requested{false};

void SignalHandler(int) noexcept
{
    g_stop_requested.store(true, std::memory_order_release);
}

void PrintUsage()
{
    std::cerr << "Usage: prism-inputd [options]\n"
              << "  --socket <path>           Override UDS socket path\n"
              << "  --wayland-display <name>  Override WAYLAND_DISPLAY (default: wayland-prism-0)\n"
              << "  -h, --help                Show this help\n";
}

} // namespace

int main(int argc, char **argv)
{
    std::filesystem::path socket_path;
    std::string wayland_display;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == kOptHelpShort || arg == kOptHelpLong) {
            PrintUsage();
            return 0;
        }
        if (i + 1 >= argc) {
            std::cerr << "prism-inputd: option '" << arg << "' requires a value\n";
            return 2;
        }
        const std::string_view value(argv[++i]);
        if (arg == kOptSocket) {
            socket_path = value;
        } else if (arg == kOptWaylandDisplay) {
            wayland_display = std::string(value);
        } else {
            std::cerr << "prism-inputd: unknown option '" << arg << "'\n";
            return 2;
        }
    }

    ::signal(SIGPIPE, SIG_IGN);
    ::signal(SIGINT, SignalHandler);
    ::signal(SIGTERM, SignalHandler);

    prism::input::InputServer server(std::move(socket_path), std::move(wayland_display));
    std::string diag;
    if (!server.Start(&diag)) {
        std::cerr << "prism-inputd: " << diag << '\n';
        return 1;
    }

    return server.Run(g_stop_requested);
}
