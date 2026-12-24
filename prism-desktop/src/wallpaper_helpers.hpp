#pragma once

#include "prism/contracts/app_control.h"
#include "prism/contracts/shortcut_keys.hpp"
#include "prism/protocols/shortcuts.hpp"

#include <nlohmann/json.hpp>

#include <array>
#include <cctype>
#include <cstdint>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <unistd.h>

namespace prism::desktop {

inline constexpr std::string_view kPngExtension = ".png";
inline constexpr std::string_view kSandboxWallpaperDir = "wallpapers/";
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

inline std::filesystem::path UserWallpaperCacheDir()
{
    return std::filesystem::path(PRISM_USER_WALLPAPER_TMP_DIR);
}

inline bool ValidUserWallpaperFilename(std::string_view fname) noexcept
{
    return !fname.empty() && fname.size() <= 128U && fname.find('/') == std::string_view::npos &&
           fname.find('\\') == std::string_view::npos && fname != "." && fname != "..";
}

inline std::string ReadFdBounded(int fd, std::size_t max_bytes)
{
    std::string bytes;
    std::array<char, 16384> buf{};
    while (bytes.size() < max_bytes) {
        const ssize_t n = ::read(fd, buf.data(), buf.size());
        if (n <= 0) {
            break;
        }
        bytes.append(buf.data(), static_cast<std::size_t>(n));
    }
    return bytes;
}

inline bool WriteAllFd(int fd, std::string_view bytes) noexcept
{
    std::size_t written = 0U;
    while (written < bytes.size()) {
        const ssize_t n = ::write(fd, bytes.data() + written, bytes.size() - written);
        if (n <= 0) {
            return false;
        }
        written += static_cast<std::size_t>(n);
    }
    return true;
}

inline bool WriteCacheWallpaperAtomic(std::string_view filename, std::string_view bytes)
{
    if (!ValidUserWallpaperFilename(filename)) {
        return false;
    }
    const auto dir = UserWallpaperCacheDir();
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        return false;
    }
    const auto tmp_path = dir / (std::string(filename) + ".tmp");
    const auto dst_path = dir / std::string(filename);
    {
        std::ofstream out(tmp_path, std::ios::binary | std::ios::trunc);
        if (!out) {
            return false;
        }
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!out.good()) {
            return false;
        }
    }
    std::filesystem::rename(tmp_path, dst_path, ec);
    return !ec;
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

inline std::string UnwrapJsonString(std::string_view raw)
{
    const auto parsed = nlohmann::json::parse(raw, nullptr, false);
    if (!parsed.is_discarded() && parsed.is_string()) {
        return parsed.get<std::string>();
    }
    return std::string(raw);
}

inline bool ParseJsonBool(std::string_view raw, bool fallback)
{
    const auto parsed = nlohmann::json::parse(raw, nullptr, false);
    if (!parsed.is_discarded() && parsed.is_boolean()) {
        return parsed.get<bool>();
    }
    return fallback;
}

} // namespace prism::desktop
