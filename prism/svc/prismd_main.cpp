#include "daemon_server.hpp"

#include <array>
#include <csignal>
#include <iostream>
#include <string_view>

namespace {

enum class CliFlag : std::uint8_t {
    Socket,
    DataDir,
    AppsDir,
    Help,
};

constexpr std::array<std::pair<std::string_view, CliFlag>, 4> kCliFlags = {{
    {"--socket", CliFlag::Socket},
    {"--data-dir", CliFlag::DataDir},
    {"--apps-dir", CliFlag::AppsDir},
    {"--help", CliFlag::Help},
}};

static prism::svc::PrismDaemon *g_daemon = nullptr;

static void OnShutdownSignal(int) noexcept
{
    if (g_daemon) {
        g_daemon->Stop();
    }
}

static bool ParseFlag(std::string_view arg, CliFlag &out) noexcept
{
    for (const auto &[text, flag] : kCliFlags) {
        if (text == arg) {
            out = flag;
            return true;
        }
    }
    return false;
}

static void PrintUsage()
{
    std::cout << "Usage: prismd [--socket <path>] [--data-dir <dir>] [--apps-dir <dir>]\n";
}

} // namespace

int main(int argc, char **argv)
{
    prism::svc::DaemonConfig config;
    config.app_roots.emplace_back("/usr/share/prism/apps");

    for (int i = 1; i < argc; ++i) {
        CliFlag flag{};
        if (!ParseFlag(argv[i], flag)) {
            std::cerr << "prismd: unknown option '" << argv[i] << "'\n";
            PrintUsage();
            return 2;
        }

        if (flag == CliFlag::Help) {
            PrintUsage();
            return 0;
        }

        if (i + 1 >= argc) {
            std::cerr << "prismd: option '" << argv[i] << "' requires a value\n";
            return 2;
        }

        const std::string_view value = argv[++i];
        if (flag == CliFlag::Socket) {
            config.socket_path = value;
        } else if (flag == CliFlag::DataDir) {
            config.data_dir = value;
        } else if (flag == CliFlag::AppsDir) {
            config.app_roots.emplace_back(value);
        }
    }

    prism::svc::PrismDaemon daemon(std::move(config));
    daemon.RegisterDefaultPhaseAModules();

    if (!daemon.Start()) {
        std::cerr << "prismd: failed to bind service socket '" << daemon.SocketPath().string()
                  << "'\n";
        return 1;
    }

    g_daemon = &daemon;
    std::signal(SIGINT, OnShutdownSignal);
    std::signal(SIGTERM, OnShutdownSignal);

    daemon.Run();
    g_daemon = nullptr;
    return 0;
}
