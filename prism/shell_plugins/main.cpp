#include "builtin_plugins.hpp"
#include "plugin_daemon.hpp"

#include "prism/session/readiness.hpp"

#include <csignal>
#include <iostream>
#include <string_view>

namespace {

prism::shell_plugins::PluginDaemon *g_daemon = nullptr;

void OnShutdownSignal(int) noexcept
{
    if (g_daemon) {
        g_daemon->Stop();
    }
}

void PrintUsage()
{
    std::cout << "Usage: prism-shell-plugins [--socket <prismd.sock>]\n";
}

} // namespace

int main(int argc, char **argv)
{
    prism::shell_plugins::PluginDaemonConfig config;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--help" || arg == "-h") {
            PrintUsage();
            return 0;
        }
        if (arg == "--socket" && i + 1 < argc) {
            config.prismd_socket = argv[++i];
            continue;
        }
        std::cerr << "prism-shell-plugins: unknown option '" << arg << "'\n";
        PrintUsage();
        return 2;
    }

    prism::shell_plugins::PluginDaemon daemon(std::move(config),
                                              prism::shell_plugins::CreateBuiltinPlugins());
    g_daemon = &daemon;
    std::signal(SIGINT, OnShutdownSignal);
    std::signal(SIGTERM, OnShutdownSignal);
    (void)prism::session::NotifyServiceReady();

    const int rc = daemon.Run();
    g_daemon = nullptr;
    return rc;
}
