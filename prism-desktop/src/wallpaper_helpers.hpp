#pragma once

#include "prism/contracts/app_control.h"
#include "prism/contracts/shortcut_keys.hpp"
#include "prism/protocols/shortcuts.hpp"

#include <array>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <dlfcn.h>
#include <filesystem>
#include <string>
#include <string_view>

namespace prism::desktop {

inline constexpr std::string_view kPngExtension = ".png";
inline constexpr std::string_view kShortcutWallpaperPicker = "desktop.wallpaper_picker.toggle";

inline std::filesystem::path ResolveAssetsRoot()
{
    Dl_info info{};
    if (::dladdr(reinterpret_cast<const void *>(&ResolveAssetsRoot), &info) != 0 &&
        info.dli_fname && *info.dli_fname) {
        const auto candidate = std::filesystem::path(info.dli_fname).parent_path() / "assets";
        std::error_code ec;
        if (std::filesystem::is_directory(candidate, ec)) {
            return candidate;
        }
    }
    return "/usr/share/prism/apps/prism_desktop/assets";
}

inline std::filesystem::path ResolveUserWallpaperDir()
{
    if (const char *xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg) {
        return std::filesystem::path(xdg) / PRISM_USER_WALLPAPER_SUBDIR;
    }
    if (const char *home = std::getenv("HOME"); home && *home) {
        return std::filesystem::path(home) / ".local/share" / PRISM_USER_WALLPAPER_SUBDIR;
    }
    return {};
}

inline bool HasPngExtension(const std::filesystem::path &path)
{
    std::string ext = path.extension().string();
    for (char &ch : ext) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return ext == kPngExtension;
}

inline bool HasPngSignature(std::string_view bytes) noexcept
{
    static constexpr std::array<unsigned char, 8> kSig = {0x89, 'P',  'N',  'G',
                                                          0x0D, 0x0A, 0x1A, 0x0A};
    if (bytes.size() < kSig.size()) {
        return false;
    }
    for (std::size_t i = 0; i < kSig.size(); ++i) {
        if (static_cast<unsigned char>(bytes[i]) != kSig[i]) {
            return false;
        }
    }
    return true;
}

inline std::uint64_t Fnv1a64(std::string_view data) noexcept
{
    std::uint64_t hash = 14695981039346656037ULL;
    for (const unsigned char b : data) {
        hash ^= b;
        hash *= 1099511628211ULL;
    }
    return hash;
}

inline proto::shortcuts::Register BuildDesktopShortcutsRequest()
{
    proto::shortcuts::Register req;
    proto::shortcuts::ShortcutSpec wp{};
    wp.shortcut_id = std::string(kShortcutWallpaperPicker);
    wp.title = "Wallpaper Picker";
    wp.category = "Desktop";
    wp.default_combo.modifiers = contracts::kShortcutModSuper;
    wp.default_combo.keysym = contracts::kKeyW;
    wp.scope = proto::shortcuts::ShortcutScope::SystemShell;
    req.items.push_back(std::move(wp));
    return req;
}

} // namespace prism::desktop
