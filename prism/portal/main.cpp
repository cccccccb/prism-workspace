#include "portal_daemon.hpp"

#include <array>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string_view>

namespace {

enum class CliFlag : std::uint8_t {
    WaylandDisplay,
    PrismdSocket,
    ChooserPirPath,
    DialogPirPath,
    NotifyDesktopPirPath,
    NotifyToastPirPath,
    SidebarConfig,
    ThemesRoot,
    ThemeId,
    ColorScheme,
    FontPath,
    Help,
};

enum class ParseResult : std::uint8_t {
    Ok,
    ExitHelp,
    Error,
};

struct CliFlagEntry {
    std::string_view name;
    CliFlag flag;
    bool takes_value;
};

constexpr std::array<CliFlagEntry, 12> kCliFlags = {{
    {"--wayland-display", CliFlag::WaylandDisplay, true},
    {"--prismd-socket", CliFlag::PrismdSocket, true},
    {"--chooser-pir", CliFlag::ChooserPirPath, true},
    {"--dialog-pir", CliFlag::DialogPirPath, true},
    {"--notify-desktop-pir", CliFlag::NotifyDesktopPirPath, true},
    {"--notify-toast-pir", CliFlag::NotifyToastPirPath, true},
    {"--sidebar-config", CliFlag::SidebarConfig, true},
    {"--themes-root", CliFlag::ThemesRoot, true},
    {"--theme", CliFlag::ThemeId, true},
    {"--color-scheme", CliFlag::ColorScheme, true},
    {"--font", CliFlag::FontPath, true},
    {"--help", CliFlag::Help, false},
}};

prism::portal::PortalDaemon *g_daemon = nullptr;

void OnSignal(int) noexcept
{
    if (g_daemon) {
        g_daemon->Stop();
    }
}

const CliFlagEntry *FindFlag(std::string_view arg) noexcept
{
    for (const auto &entry : kCliFlags) {
        if (entry.name == arg) {
            return &entry;
        }
    }
    return nullptr;
}

void PrintUsage()
{
    std::cout
        << "Usage: prism-portal [--wayland-display <sock>] [--prismd-socket <path>]\n"
        << "                    [--chooser-pir <file_chooser.pir>] [--dialog-pir <dialog.pir>]\n"
        << "                    [--sidebar-config <json>] [--themes-root <dir>]\n"
        << "                    [--theme <id>] [--color-scheme dark|light] [--font <ttf>]\n";
}

void ApplyDefaultPaths(prism::portal::PortalDaemonConfig &cfg)
{
    if (const char *wl = std::getenv("WAYLAND_DISPLAY"); wl && *wl != '\0') {
        cfg.wayland_display = wl;
    }

    std::error_code ec;
    const auto self = std::filesystem::canonical("/proc/self/exe", ec);
    if (!ec && self.has_parent_path() && self.parent_path().has_parent_path()) {
        const auto prefix = self.parent_path().parent_path();
        const auto share_dir = prefix / "share/prism/portal";
        const auto share_chooser_pir = share_dir / "file_chooser.pir";
        if (std::filesystem::is_regular_file(share_chooser_pir, ec)) {
            cfg.chooser_pir_path = share_chooser_pir;
        }
        const auto share_chooser_prism = share_dir / "file_chooser.prism";
        if (std::filesystem::is_regular_file(share_chooser_prism, ec)) {
            cfg.chooser_prism_source_path = share_chooser_prism;
        }
        const auto share_dialog_pir = share_dir / "dialog.pir";
        if (std::filesystem::is_regular_file(share_dialog_pir, ec)) {
            cfg.dialog_pir_path = share_dialog_pir;
        }
        const auto share_dialog_prism = share_dir / "dialog.prism";
        if (std::filesystem::is_regular_file(share_dialog_prism, ec)) {
            cfg.dialog_prism_source_path = share_dialog_prism;
        }
        const auto share_notify_desktop_pir = share_dir / "notify_desktop.pir";
        if (std::filesystem::is_regular_file(share_notify_desktop_pir, ec)) {
            cfg.notify_desktop_pir_path = share_notify_desktop_pir;
        }
        const auto share_notify_desktop_prism = share_dir / "notify_desktop.prism";
        if (std::filesystem::is_regular_file(share_notify_desktop_prism, ec)) {
            cfg.notify_desktop_prism_source_path = share_notify_desktop_prism;
        }
        const auto share_notify_toast_pir = share_dir / "notify_toast.pir";
        if (std::filesystem::is_regular_file(share_notify_toast_pir, ec)) {
            cfg.notify_toast_pir_path = share_notify_toast_pir;
        }
        const auto share_notify_toast_prism = share_dir / "notify_toast.prism";
        if (std::filesystem::is_regular_file(share_notify_toast_prism, ec)) {
            cfg.notify_toast_prism_source_path = share_notify_toast_prism;
        }
        const auto share_sidebar = share_dir / "sidebar.json";
        if (std::filesystem::is_regular_file(share_sidebar, ec)) {
            cfg.sidebar_config_path = share_sidebar;
        }
        const auto share_themes = prefix / "share/prism/themes";
        if (std::filesystem::is_directory(share_themes, ec)) {
            cfg.themes_root = share_themes;
        }
    }
}

void ApplyFlag(CliFlag flag, std::string_view value, prism::portal::PortalDaemonConfig &cfg)
{
    switch (flag) {
    case CliFlag::WaylandDisplay:
        cfg.wayland_display = std::string(value);
        break;
    case CliFlag::PrismdSocket:
        cfg.prismd_socket = value;
        break;
    case CliFlag::ChooserPirPath:
        cfg.chooser_pir_path = value;
        break;
    case CliFlag::DialogPirPath:
        cfg.dialog_pir_path = value;
        break;
    case CliFlag::NotifyDesktopPirPath:
        cfg.notify_desktop_pir_path = value;
        break;
    case CliFlag::NotifyToastPirPath:
        cfg.notify_toast_pir_path = value;
        break;
    case CliFlag::SidebarConfig:
        cfg.sidebar_config_path = value;
        break;
    case CliFlag::ThemesRoot:
        cfg.themes_root = value;
        break;
    case CliFlag::ThemeId:
        cfg.theme_id = std::string(value);
        break;
    case CliFlag::ColorScheme:
        cfg.color_scheme = std::string(value);
        break;
    case CliFlag::FontPath:
        cfg.font_path = std::string(value);
        break;
    case CliFlag::Help:
        break;
    }
}

ParseResult ParseArgs(int argc, char **argv, prism::portal::PortalDaemonConfig &cfg)
{
    for (int i = 1; i < argc; ++i) {
        const CliFlagEntry *entry = FindFlag(argv[i]);
        if (!entry) {
            std::cerr << "prism-portal: unknown option '" << argv[i] << "'\n";
            PrintUsage();
            return ParseResult::Error;
        }
        if (entry->flag == CliFlag::Help) {
            PrintUsage();
            return ParseResult::ExitHelp;
        }
        if (i + 1 >= argc) {
            std::cerr << "prism-portal: option '" << argv[i] << "' requires a value\n";
            return ParseResult::Error;
        }
        ApplyFlag(entry->flag, argv[++i], cfg);
    }
    return ParseResult::Ok;
}

} // namespace

int main(int argc, char **argv)
{
    std::signal(SIGPIPE, SIG_IGN);

    prism::portal::PortalDaemonConfig cfg;
    ApplyDefaultPaths(cfg);

    const ParseResult parsed = ParseArgs(argc, argv, cfg);
    if (parsed == ParseResult::ExitHelp) {
        return 0;
    }
    if (parsed == ParseResult::Error) {
        return 2;
    }

    prism::portal::PortalDaemon daemon(std::move(cfg));
    if (!daemon.Initialize()) {
        std::cerr << "prism-portal: failed to initialize compiled Lumen UI\n";
        return 1;
    }

    g_daemon = &daemon;
    std::signal(SIGINT, OnSignal);
    std::signal(SIGTERM, OnSignal);

    const int rc = daemon.Run();
    g_daemon = nullptr;
    return rc;
}
