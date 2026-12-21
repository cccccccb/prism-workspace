#include "picker_daemon.hpp"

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
    PirPath,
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

constexpr std::array<CliFlagEntry, 9> kCliFlags = {{
    {"--wayland-display", CliFlag::WaylandDisplay, true},
    {"--prismd-socket", CliFlag::PrismdSocket, true},
    {"--pir", CliFlag::PirPath, true},
    {"--sidebar-config", CliFlag::SidebarConfig, true},
    {"--themes-root", CliFlag::ThemesRoot, true},
    {"--theme", CliFlag::ThemeId, true},
    {"--color-scheme", CliFlag::ColorScheme, true},
    {"--font", CliFlag::FontPath, true},
    {"--help", CliFlag::Help, false},
}};

prism::file_picker::PickerDaemon *g_daemon = nullptr;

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
    std::cout << "Usage: prism-file-picker [--wayland-display <sock>] [--prismd-socket <path>]\n"
              << "                         [--pir <file_picker.pir>] [--sidebar-config <json>]\n"
              << "                         [--themes-root <dir>] [--theme <id>]\n"
              << "                         [--color-scheme dark|light] [--font <ttf>]\n";
}

void ApplyDefaultPaths(prism::file_picker::PickerDaemonConfig &cfg)
{
    if (const char *wl = std::getenv("WAYLAND_DISPLAY"); wl && *wl != '\0') {
        cfg.wayland_display = wl;
    }

    std::error_code ec;
    const auto self = std::filesystem::canonical("/proc/self/exe", ec);
    if (!ec && self.has_parent_path() && self.parent_path().has_parent_path()) {
        const auto prefix = self.parent_path().parent_path();
        const auto share_pir = prefix / "share/prism/file_picker/file_picker.pir";
        if (std::filesystem::is_regular_file(share_pir, ec)) {
            cfg.pir_path = share_pir;
        }
        const auto share_prism = prefix / "share/prism/file_picker/file_picker.prism";
        if (std::filesystem::is_regular_file(share_prism, ec)) {
            cfg.prism_source_path = share_prism;
        }
        const auto share_sidebar = prefix / "share/prism/file_picker/sidebar.json";
        if (std::filesystem::is_regular_file(share_sidebar, ec)) {
            cfg.sidebar_config_path = share_sidebar;
        }
        const auto share_themes = prefix / "share/prism/themes";
        if (std::filesystem::is_directory(share_themes, ec)) {
            cfg.themes_root = share_themes;
        }
    }
}

void ApplyFlag(CliFlag flag, std::string_view value, prism::file_picker::PickerDaemonConfig &cfg)
{
    switch (flag) {
    case CliFlag::WaylandDisplay:
        cfg.wayland_display = std::string(value);
        break;
    case CliFlag::PrismdSocket:
        cfg.prismd_socket = value;
        break;
    case CliFlag::PirPath:
        cfg.pir_path = value;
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

ParseResult ParseArgs(int argc, char **argv, prism::file_picker::PickerDaemonConfig &cfg)
{
    for (int i = 1; i < argc; ++i) {
        const CliFlagEntry *entry = FindFlag(argv[i]);
        if (!entry) {
            std::cerr << "prism-file-picker: unknown option '" << argv[i] << "'\n";
            PrintUsage();
            return ParseResult::Error;
        }
        if (entry->flag == CliFlag::Help) {
            PrintUsage();
            return ParseResult::ExitHelp;
        }
        if (i + 1 >= argc) {
            std::cerr << "prism-file-picker: option '" << argv[i] << "' requires a value\n";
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

    prism::file_picker::PickerDaemonConfig cfg;
    ApplyDefaultPaths(cfg);

    const ParseResult parsed = ParseArgs(argc, argv, cfg);
    if (parsed == ParseResult::ExitHelp) {
        return 0;
    }
    if (parsed == ParseResult::Error) {
        return 2;
    }

    prism::file_picker::PickerDaemon daemon(std::move(cfg));
    if (!daemon.Initialize()) {
        std::cerr << "prism-file-picker: failed to initialize compiled Lumen UI\n";
        return 1;
    }

    g_daemon = &daemon;
    std::signal(SIGINT, OnSignal);
    std::signal(SIGTERM, OnSignal);

    const int rc = daemon.Run();
    g_daemon = nullptr;
    return rc;
}
