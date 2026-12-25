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
    TrustDir,
    HardwareDir,
    PresetsDir,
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

constexpr std::array<CliFlagEntry, 8> kCliFlags = {{
    {"--socket", CliFlag::Socket, true},
    {"--data-dir", CliFlag::DataDir, true},
    {"--apps-dir", CliFlag::AppsDir, true},
    {"--trust-dir", CliFlag::TrustDir, true},
    {"--hardware-dir", CliFlag::HardwareDir, true},
    {"--presets-dir", CliFlag::PresetsDir, true},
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

static std::filesystem::path ResolveDefaultSvcSubdir(std::string_view subdir)
{
    std::error_code ec;
    const auto self = std::filesystem::canonical("/proc/self/exe", ec);
    if (!ec && self.has_parent_path() && self.parent_path().has_parent_path()) {
        const auto relative =
            self.parent_path().parent_path() / "share" / "prism" / "svc" / std::string(subdir);
        if (std::filesystem::is_directory(relative, ec) && !ec) {
            return relative;
        }
    }
    return std::filesystem::path("/usr/share/prism/svc") / std::string(subdir);
}

static void PrintUsage()
{
    std::cout << "Usage: prismd [--socket <path>] [--data-dir <dir>] [--apps-dir <dir>]\n"
              << "              [--trust-dir <dir>] [--hardware-dir <dir>] [--presets-dir <dir>]\n"
              << "              [--allow-unregistered-dev]\n";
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
    case CliFlag::TrustDir:
        config.trust_dirs.emplace_back(value);
        break;
    case CliFlag::HardwareDir:
        config.hardware_dirs.emplace_back(value);
        break;
    case CliFlag::PresetsDir:
        config.presets_dirs.emplace_back(value);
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

    const ParseArgsResult parsed = ParseCliArgs(argc, argv, config);
    if (parsed == ParseArgsResult::ExitHelp) {
        return 0;
    }
    if (parsed == ParseArgsResult::Error) {
        return 2;
    }
    if (config.trust_dirs.empty()) {
        config.trust_dirs.push_back(ResolveDefaultSvcSubdir("trust.d"));
    }
    if (config.hardware_dirs.empty()) {
        config.hardware_dirs.push_back(ResolveDefaultSvcSubdir("hardware.d"));
    }
    if (config.presets_dirs.empty()) {
        config.presets_dirs.push_back(ResolveDefaultSvcSubdir("presets.d"));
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
