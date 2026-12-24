#include "daemon_server.hpp"

#include "prism/session/readiness.hpp"

#include <array>
#include <csignal>
#include <filesystem>
#include <iostream>
#include <string_view>

namespace {

enum class CliFlag : std::uint8_t {
    Socket,
    DataDir,
    AppsDir,
    AuthorityBin,
    DevClientBin,
    PortalBin,
    ShellPluginBin,
    CompositorBin,
    AllowUnregisteredDev,
    Help,
};

enum class ParseArgsResult : std::uint8_t {
    Ok,
    ExitHelp,
    Error,
};

struct CliFlagEntry {
    std::string_view text;
    CliFlag flag;
    bool takes_value;
};

constexpr std::array<CliFlagEntry, 10> kCliFlags = {{
    {"--socket", CliFlag::Socket, true},
    {"--data-dir", CliFlag::DataDir, true},
    {"--apps-dir", CliFlag::AppsDir, true},
    {"--authority-bin", CliFlag::AuthorityBin, true},
    {"--dev-client-bin", CliFlag::DevClientBin, true},
    {"--portal-bin", CliFlag::PortalBin, true},
    {"--shell-plugin-bin", CliFlag::ShellPluginBin, true},
    {"--compositor-bin", CliFlag::CompositorBin, true},
    {"--allow-unregistered-dev", CliFlag::AllowUnregisteredDev, false},
    {"--help", CliFlag::Help, false},
}};

static prism::svc::PrismDaemon *g_daemon = nullptr;

static void OnShutdownSignal(int) noexcept
{
    if (g_daemon) {
        g_daemon->Stop();
    }
}

static const CliFlagEntry *FindFlag(std::string_view arg) noexcept
{
    for (const auto &entry : kCliFlags) {
        if (entry.text == arg) {
            return &entry;
        }
    }
    return nullptr;
}

static void RegisterSiblingTrustedBinaries(prism::svc::DaemonConfig &config)
{
    std::error_code ec;
    const auto self = std::filesystem::canonical("/proc/self/exe", ec);
    if (ec || !self.has_parent_path()) {
        return;
    }

    const auto bin_dir = self.parent_path();
    config.trusted_authority_binaries.push_back(bin_dir / "prism-launcher");
    config.trusted_dev_binaries.push_back(bin_dir / "prism-mcp");
    config.trusted_portal_binaries.push_back(bin_dir / "prism-portal");
    config.trusted_shell_plugin_binaries.push_back(bin_dir / "prism-shell-plugins");
    config.trusted_compositor_binaries.push_back(bin_dir / "prism-wm");
}

static void PrintUsage()
{
    std::cout << "Usage: prismd [--socket <path>] [--data-dir <dir>] [--apps-dir <dir>]\n"
              << "              [--authority-bin <path>] [--dev-client-bin <path>]\n"
              << "              [--portal-bin <path>] [--allow-unregistered-dev]\n";
}

static void ApplyFlagValue(CliFlag flag, std::string_view value, prism::svc::DaemonConfig &config)
{
    switch (flag) {
    case CliFlag::Socket:
        config.socket_path = value;
        break;
    case CliFlag::DataDir:
        config.data_dir = value;
        break;
    case CliFlag::AppsDir:
        config.app_roots.emplace_back(value);
        break;
    case CliFlag::AuthorityBin:
        config.trusted_authority_binaries.emplace_back(value);
        break;
    case CliFlag::DevClientBin:
        config.trusted_dev_binaries.emplace_back(value);
        break;
    case CliFlag::PortalBin:
        config.trusted_portal_binaries.emplace_back(value);
        break;
    case CliFlag::ShellPluginBin:
        config.trusted_shell_plugin_binaries.emplace_back(value);
        break;
    case CliFlag::CompositorBin:
        config.trusted_compositor_binaries.emplace_back(value);
        break;
    case CliFlag::AllowUnregisteredDev:
    case CliFlag::Help:
        break;
    }
}

static ParseArgsResult ParseCliArgs(int argc, char **argv, prism::svc::DaemonConfig &config)
{
    for (int i = 1; i < argc; ++i) {
        const CliFlagEntry *entry = FindFlag(argv[i]);
        if (!entry) {
            std::cerr << "prismd: unknown option '" << argv[i] << "'\n";
            PrintUsage();
            return ParseArgsResult::Error;
        }
        if (entry->flag == CliFlag::Help) {
            PrintUsage();
            return ParseArgsResult::ExitHelp;
        }
        if (entry->flag == CliFlag::AllowUnregisteredDev) {
            config.strict_authority_mode = false;
            continue;
        }
        if (i + 1 >= argc) {
            std::cerr << "prismd: option '" << argv[i] << "' requires a value\n";
            return ParseArgsResult::Error;
        }
        ApplyFlagValue(entry->flag, argv[++i], config);
    }
    return ParseArgsResult::Ok;
}

} // namespace

int main(int argc, char **argv)
{
    prism::svc::DaemonConfig config;
    config.strict_authority_mode = true;
    config.app_roots.emplace_back("/usr/share/prism/apps");
    RegisterSiblingTrustedBinaries(config);

    const ParseArgsResult parsed = ParseCliArgs(argc, argv, config);
    if (parsed == ParseArgsResult::ExitHelp) {
        return 0;
    }
    if (parsed == ParseArgsResult::Error) {
        return 2;
    }

    prism::svc::PrismDaemon daemon(std::move(config));
    daemon.RegisterCoreModules();

    if (!daemon.Start()) {
        std::cerr << "prismd: failed to bind service socket '" << daemon.SocketPath().string()
                  << "'\n";
        return 1;
    }

    g_daemon = &daemon;
    std::signal(SIGINT, OnShutdownSignal);
    std::signal(SIGTERM, OnShutdownSignal);
    (void)prism::session::NotifyServiceReady();

    daemon.Run();
    g_daemon = nullptr;
    return 0;
}
