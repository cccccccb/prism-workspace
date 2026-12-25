#include "desktop_module.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cstdio>
#include <fstream>
#include <unistd.h>

namespace prism::desktop {

namespace {

constexpr std::string_view kWallpaperKey = "system.desktop.wallpaper";
constexpr std::string_view kDefaultWallpaperId = "anime_girl";
constexpr std::string_view kDefaultWallpaperUri = "wallpapers/anime_girl.png";
constexpr std::string_view kWallpaperUriPrefix = "wallpapers/";
constexpr std::string_view kWallpaperThumbPrefix = "wallpapers/thumbs/";
constexpr std::string_view kUserWallpaperPrefix = PRISM_USER_WALLPAPER_URI_PREFIX;
constexpr std::size_t kMaxWallpaperBytes = 32U * 1024U * 1024U;

struct IgnoreWallpaperSetCallback {
    void operator()(prism::app::ServiceResult<proto::settings::Set::Reply>) const noexcept
    {
    }
};

} // namespace

struct DesktopModule::ChooserCallback {
    DesktopModule *module{nullptr};

    void operator()(prism::app::ServiceResult<proto::file_chooser::OpenReply> r) const
    {
        if (module && r.Ok() && r.value.accepted && !r.value.items.empty()) {
            module->ImportGrantedWallpaper(r.value.items.front());
        }
    }
};

struct DesktopModule::OpenFdCallback {
    DesktopModule *module{nullptr};

    void operator()(prism::app::ServiceResult<proto::fs::OpenFdReply> r) const
    {
        if (module) {
            module->OnGrantedWallpaperFd(r.Ok(), r.attached_fd);
        } else if (r.attached_fd >= 0) {
            ::close(r.attached_fd);
        }
    }
};

struct DesktopModule::PersistWallpaperFdCallback {
    std::string bytes;

    void operator()(prism::app::ServiceResult<proto::fs::OpenFdReply> r) const
    {
        if (r.attached_fd >= 0) {
            if (r.Ok()) {
                (void)WriteAllFd(r.attached_fd, bytes);
            }
            ::close(r.attached_fd);
        }
    }
};

struct DesktopModule::LoadWallpaperFdCallback {
    DesktopModule *module{nullptr};
    std::string filename;

    void operator()(prism::app::ServiceResult<proto::fs::OpenFdReply> r) const
    {
        if (module) {
            module->OnSandboxWallpaperLoaded(filename, r.Ok(), r.attached_fd);
        } else if (r.attached_fd >= 0) {
            ::close(r.attached_fd);
        }
    }
};

void DesktopModule::DiscoverWallpapers()
{
    wallpapers_.clear();
    const auto wp_dir = assets_root_ / "wallpapers";
    std::error_code ec;
    if (std::filesystem::is_directory(wp_dir, ec)) {
        std::vector<std::filesystem::path> files;
        for (const auto &entry : std::filesystem::directory_iterator(wp_dir, ec)) {
            if (entry.is_regular_file(ec) && HasPngExtension(entry.path())) {
                files.push_back(entry.path());
            }
        }
        std::sort(files.begin(), files.end());
        std::vector<std::uint64_t> seen_hashes;
        for (const auto &file : files) {
            std::ifstream probe(file, std::ios::binary);
            std::string sample(4096U, '\0');
            probe.read(sample.data(), static_cast<std::streamsize>(sample.size()));
            sample.resize(static_cast<std::size_t>(probe.gcount()));
            const auto fsize = std::filesystem::file_size(file, ec);
            const std::uint64_t sig =
                Fnv1a64(sample) ^ (static_cast<std::uint64_t>(fsize) * 1099511628211ULL);
            if (std::find(seen_hashes.begin(), seen_hashes.end(), sig) != seen_hashes.end()) {
                continue;
            }
            seen_hashes.push_back(sig);

            const std::string name = file.filename().string();
            const auto thumb_file = wp_dir / "thumbs" / name;
            const std::string uri = std::string(kWallpaperUriPrefix) + name;
            const std::string thumb = std::filesystem::is_regular_file(thumb_file, ec)
                                          ? (std::string(kWallpaperThumbPrefix) + name)
                                          : uri;
            wallpapers_.push_back({file.stem().string(), uri, thumb});
        }
    }

    if (wallpapers_.empty()) {
        wallpapers_.push_back({std::string(kDefaultWallpaperId), std::string(kDefaultWallpaperUri),
                               std::string(kDefaultWallpaperUri)});
    }

    active_wallpaper_uri_ = wallpapers_.front().uri;
    for (const auto &wp : wallpapers_) {
        if (wp.id == kDefaultWallpaperId) {
            active_wallpaper_uri_ = wp.uri;
            break;
        }
    }
}

std::string DesktopModule::ResolveWallpaperUri(std::string_view id_or_uri) const
{
    if (id_or_uri.empty()) {
        return active_wallpaper_uri_;
    }
    if (id_or_uri.starts_with(kUserWallpaperPrefix)) {
        const std::string_view fname = id_or_uri.substr(kUserWallpaperPrefix.size());
        std::error_code ec;
        if (ValidUserWallpaperFilename(fname) &&
            std::filesystem::is_regular_file(UserWallpaperCacheDir() / std::string(fname), ec)) {
            return std::string(id_or_uri);
        }
        return active_wallpaper_uri_;
    }
    for (const auto &wp : wallpapers_) {
        if (wp.id == id_or_uri || wp.uri == id_or_uri) {
            return wp.uri;
        }
    }
    return active_wallpaper_uri_;
}

void DesktopModule::ApplyWallpaperSelection(const std::string &id_or_uri, bool persist)
{
    if (id_or_uri.starts_with(kUserWallpaperPrefix)) {
        const std::string_view fname =
            std::string_view(id_or_uri).substr(kUserWallpaperPrefix.size());
        std::error_code ec;
        if (ValidUserWallpaperFilename(fname) &&
            !std::filesystem::is_regular_file(UserWallpaperCacheDir() / std::string(fname), ec)) {
            RequestSandboxWallpaper(std::string(fname));
            return;
        }
    }
    const std::string resolved = ResolveWallpaperUri(id_or_uri);
    if (resolved.empty() || resolved == active_wallpaper_uri_) {
        return;
    }
    active_wallpaper_uri_ = resolved;
    if (persist) {
        PersistWallpaper();
    }
    PublishWallpaperState();
}

void DesktopModule::RequestSandboxWallpaper(std::string filename)
{
    if (!bus_.Available() || !ValidUserWallpaperFilename(filename)) {
        return;
    }
    proto::fs::OpenFd req;
    req.path = std::string(kSandboxWallpaperDir) + filename;
    req.writable = false;
    load_wp_call_ = bus_.Send(req, LoadWallpaperFdCallback{this, std::move(filename)});
}

void DesktopModule::OnSandboxWallpaperLoaded(const std::string &filename, bool ok, int fd)
{
    if (fd < 0) {
        return;
    }
    const std::string bytes = ReadFdBounded(fd, kMaxWallpaperBytes);
    ::close(fd);
    if (!ok || bytes.empty() || bytes.size() >= kMaxWallpaperBytes || !HasPngSignature(bytes)) {
        return;
    }
    if (WriteCacheWallpaperAtomic(filename, bytes)) {
        ApplyWallpaperSelection(std::string(kUserWallpaperPrefix) + filename, false);
    }
}

void DesktopModule::PersistWallpaper()
{
    if (!bus_.Available()) {
        return;
    }
    proto::settings::Set req;
    req.key = std::string(kWallpaperKey);
    req.value_json = nlohmann::json(active_wallpaper_uri_).dump();
    settings_set_call_ = bus_.Send(req, IgnoreWallpaperSetCallback{});
}

void DesktopModule::OpenCustomWallpaperChooser()
{
    if (!bus_.Available()) {
        return;
    }
    TogglePopup("");

    proto::file_chooser::Open req;
    req.mode = proto::file_chooser::Mode::OpenFile;
    req.title = "Choose Wallpaper";
    req.accept_label = "Apply";
    req.parent_window = bus_.ExportParentWindow();
    req.max_items = 1U;
    proto::file_chooser::FileFilter img_filter;
    img_filter.label = "PNG Images (*.png)";
    img_filter.globs = {"*.png"};
    req.filters.push_back(std::move(img_filter));

    chooser_call_ = bus_.Send(req, ChooserCallback{this});
}

void DesktopModule::ImportGrantedWallpaper(const proto::file_chooser::GrantedFileItem &item)
{
    if (item.grant_id.empty()) {
        return;
    }
    proto::fs::OpenGrantedFd req;
    req.grant_id = item.grant_id;
    req.writable = false;
    open_fd_call_ = bus_.Send(req, OpenFdCallback{this});
}

void DesktopModule::OnGrantedWallpaperFd(bool ok, int fd)
{
    if (fd < 0) {
        return;
    }
    std::string bytes = ReadFdBounded(fd, kMaxWallpaperBytes);
    ::close(fd);
    if (!ok || bytes.empty() || bytes.size() >= kMaxWallpaperBytes || !HasPngSignature(bytes)) {
        return;
    }

    char hex[24]{};
    std::snprintf(hex, sizeof(hex), "%016llx", static_cast<unsigned long long>(Fnv1a64(bytes)));
    const std::string filename = std::string("custom_") + hex + std::string(kPngExtension);
    if (!WriteCacheWallpaperAtomic(filename, bytes)) {
        return;
    }

    if (bus_.Available()) {
        proto::fs::OpenFd req;
        req.path = std::string(kSandboxWallpaperDir) + filename;
        req.writable = true;
        req.create = true;
        req.truncate = true;
        persist_wp_call_ = bus_.Send(req, PersistWallpaperFdCallback{std::move(bytes)});
    }
    ApplyWallpaperSelection(std::string(kUserWallpaperPrefix) + filename, true);
}

void DesktopModule::PublishWallpaperState()
{
    const auto batch = writer_.Batch();
    WriteWallpaperSlots();
}

void DesktopModule::WriteWallpaperSlots()
{
    ActiveWallpaper active_row{};
    active_row.key = active_wallpaper_uri_;
    active_row.uri = active_wallpaper_uri_;
    const std::array<ActiveWallpaper, 1> active_rows{active_row};
    writer_.SetActiveWallpaper(active_rows);

    wp_option_rows_.clear();
    if (picker_loaded_) {
        wp_option_rows_.reserve(wallpapers_.size());
        for (const auto &wp : wallpapers_) {
            WallpaperOption row{};
            row.id = wp.id;
            row.uri = wp.thumb_uri;
            row.selected = (wp.uri == active_wallpaper_uri_);
            wp_option_rows_.push_back(row);
        }
    }
    writer_.SetWallpapers(wp_option_rows_);
}

} // namespace prism::desktop
