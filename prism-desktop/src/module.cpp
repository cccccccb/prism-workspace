#include "desktop_contract.hpp"
#include "overview_model.hpp"
#include "wallpaper_helpers.hpp"

#include "prism/app/message_bus.hpp"
#include "prism/app/module_adapter.hpp"
#include "prism/app/module_support.hpp"
#include "prism/contracts/app_control.h"
#include "prism/protocols/apps.hpp"
#include "prism/protocols/file_chooser.hpp"
#include "prism/protocols/fs.hpp"
#include "prism/protocols/settings.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <unistd.h>
#include <vector>

namespace prism::desktop {

namespace {

constexpr std::string_view kWallpaperKey = "system.desktop.wallpaper";
constexpr std::string_view kShowClockKey = "system.desktop.show_clock";
constexpr std::string_view kSettingsWatchPrefix = "system.desktop.";
constexpr std::string_view kDefaultWallpaperId = "anime_girl";
constexpr std::string_view kDefaultWallpaperUri = "wallpapers/anime_girl.png";
constexpr std::string_view kWallpaperUriPrefix = "wallpapers/";
constexpr std::string_view kWallpaperThumbPrefix = "wallpapers/thumbs/";
constexpr std::string_view kUserWallpaperPrefix = PRISM_USER_WALLPAPER_URI_PREFIX;
constexpr std::string_view kWallpaperPickerPopup = "wallpaper_picker";
constexpr std::string_view kSettingsAppId = "demo_settings";
constexpr std::size_t kMaxWallpaperBytes = 32U * 1024U * 1024U;

template <typename Row>
void FillMiniTiles(Row &row, const std::array<MiniTileRect, 4> &tiles) noexcept
{
    row.has_t0 = tiles[0].valid;
    row.t0_x = tiles[0].x;
    row.t0_y = tiles[0].y;
    row.t0_w = tiles[0].w;
    row.t0_h = tiles[0].h;
    row.has_t1 = tiles[1].valid;
    row.t1_x = tiles[1].x;
    row.t1_y = tiles[1].y;
    row.t1_w = tiles[1].w;
    row.t1_h = tiles[1].h;
    row.has_t2 = tiles[2].valid;
    row.t2_x = tiles[2].x;
    row.t2_y = tiles[2].y;
    row.t2_w = tiles[2].w;
    row.t2_h = tiles[2].h;
    row.has_t3 = tiles[3].valid;
    row.t3_x = tiles[3].x;
    row.t3_y = tiles[3].y;
    row.t3_w = tiles[3].w;
    row.t3_h = tiles[3].h;
}

} // namespace

class DesktopModule {
public:
    explicit DesktopModule(const PrismHostApiV1 *host) : host_(host), writer_(host), bus_(host)
    {
        assets_root_ = ResolveAssetsRoot();
        DiscoverWallpapers();

        if (host_ &&
            host_->struct_size >=
                offsetof(PrismHostApiV1, subscribe_layout) + sizeof(host_->subscribe_layout) &&
            host_->subscribe_layout) {
            host_->subscribe_layout(host_->context, 1U);
        }

        ConnectServices();
        UpdateClockAndSchedule();
        PublishAll();
    }

    void OnTypedAction(std::uint32_t action_id, std::span<const PrismValueV1> args)
    {
        switch (static_cast<LocalAction>(action_id)) {
        case LocalAction::OpenWallpaperPicker:
            if (!picker_loaded_) {
                picker_loaded_ = true;
                PublishWallpaperState();
            }
            TogglePopup(kWallpaperPickerPopup);
            break;

        case LocalAction::SelectWallpaper: {
            SelectWallpaperPayload payload{};
            if (ActionDecoder::DecodeSelectWallpaper(args, payload) &&
                !payload.wallpaper_id.empty()) {
                ApplyWallpaperSelection(std::string(payload.wallpaper_id), true);
            }
            break;
        }

        case LocalAction::BrowseWallpaper:
            OpenCustomWallpaperChooser();
            break;

        case LocalAction::NewWorkspace:
            TogglePopup("");
            SendWorkspaceCommand(PRISM_WORKSPACE_CREATE_V1);
            SendWorkspaceCommand(PRISM_WORKSPACE_ENTER_OVERVIEW_V1);
            break;

        case LocalAction::ToggleClock:
            show_clock_ = !show_clock_;
            PersistShowClock();
            PublishClockState();
            break;

        case LocalAction::OpenSettings:
            TogglePopup("");
            LaunchApp(kSettingsAppId);
            break;

        case LocalAction::ExitOverview:
            SendWorkspaceCommand(PRISM_WORKSPACE_EXIT_OVERVIEW_V1);
            break;

        case LocalAction::SwitchWorkspace: {
            SwitchWorkspacePayload payload{};
            if (ActionDecoder::DecodeSwitchWorkspace(args, payload) && !payload.name.empty()) {
                SendWorkspaceCommand(PRISM_WORKSPACE_SWITCH_V1, 0, payload.name);
            }
            break;
        }

        case LocalAction::CreateWorkspace:
            SendWorkspaceCommand(PRISM_WORKSPACE_CREATE_V1);
            break;

        case LocalAction::RemoveWorkspace: {
            RemoveWorkspacePayload payload{};
            if (ActionDecoder::DecodeRemoveWorkspace(args, payload) && !payload.name.empty()) {
                SendWorkspaceCommand(PRISM_WORKSPACE_REMOVE_V1, 0, payload.name);
            }
            break;
        }

        case LocalAction::Count:
            break;
        }
    }

    void OnServiceReply(const PrismServiceReplyV1 &reply)
    {
        bus_.OnServiceReply(reply);
    }

    void OnServiceEvent(const PrismServiceEventV1 &event)
    {
        bus_.OnServiceEvent(event);
    }

    void Tick(std::uint64_t)
    {
        UpdateClockAndSchedule();
        PublishClockState();
    }

    void LayoutState(const PrismLayoutStateV1 &state)
    {
        const bool was_overview = overview_active_;
        if (!overview_model_.Update(state)) {
            return;
        }

        const auto &ov = overview_model_.Data();
        const bool workspace_changed = ov.active_workspace_name != active_workspace_;
        const std::string prev_time = clock_time_;
        active_workspace_ = ov.active_workspace_name;
        overview_active_ = ov.active;
        if (workspace_changed) {
            FormatClockStrings();
        }

        const auto batch = writer_.Batch();
        if (workspace_changed) {
            writer_.SetClockSubtitle(clock_subtitle_);
            if (clock_time_ != prev_time) {
                WriteClockDigits();
            }
        }
        if (ov.active) {
            WriteOverviewSlots();
        } else if (was_overview) {
            writer_.SetOverviewActive(false);
        }
    }

private:
    struct WallpaperItem {
        std::string id;
        std::string uri;
        std::string thumb_uri;
    };

    struct GetWallpaperCallback {
        DesktopModule *module{nullptr};

        void operator()(prism::app::ServiceResult<proto::settings::GetReply> r) const
        {
            if (module && r.Ok() && r.value.found && !r.value.entry.value_json.empty()) {
                module->ApplyWallpaperSelection(UnwrapJsonString(r.value.entry.value_json), false);
            }
        }
    };

    struct GetClockCallback {
        DesktopModule *module{nullptr};

        void operator()(prism::app::ServiceResult<proto::settings::GetReply> r) const
        {
            if (module && r.Ok() && r.value.found) {
                const bool next = ParseJsonBool(r.value.entry.value_json, true);
                if (next != module->show_clock_) {
                    module->show_clock_ = next;
                    module->PublishClockState();
                }
            }
        }
    };

    struct SettingsChangedCallback {
        DesktopModule *module{nullptr};

        void operator()(const proto::settings::ChangedEvent &ev, int) const
        {
            if (!module || ev.removed) {
                return;
            }
            if (ev.key == kWallpaperKey) {
                module->ApplyWallpaperSelection(UnwrapJsonString(ev.value_json), false);
            } else if (ev.key == kShowClockKey) {
                const bool next = ParseJsonBool(ev.value_json, true);
                if (next != module->show_clock_) {
                    module->show_clock_ = next;
                    module->PublishClockState();
                }
            }
        }
    };

    struct ChooserCallback {
        DesktopModule *module{nullptr};

        void operator()(prism::app::ServiceResult<proto::file_chooser::OpenReply> r) const
        {
            if (module && r.Ok() && r.value.accepted && !r.value.items.empty()) {
                module->ImportGrantedWallpaper(r.value.items.front());
            }
        }
    };

    struct OpenFdCallback {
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

    struct PersistWallpaperFdCallback {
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

    struct LoadWallpaperFdCallback {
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

    struct IgnoreSetCallback {
        void operator()(prism::app::ServiceResult<proto::settings::Set::Reply>) const noexcept
        {
        }
    };

    struct IgnoreLaunchCallback {
        void operator()(prism::app::ServiceResult<proto::apps::LaunchReply>) const noexcept
        {
        }
    };

    struct IgnoreShortcutRegCallback {
        void operator()(prism::app::ServiceResult<proto::shortcuts::RegisterReply>) const noexcept
        {
        }
    };

    struct ShortcutTriggeredCallback {
        DesktopModule *module{nullptr};

        void operator()(const proto::shortcuts::TriggeredEvent &ev, int) const
        {
            if (module && ev.shortcut_id == kShortcutWallpaperPicker) {
                if (!module->picker_loaded_) {
                    module->picker_loaded_ = true;
                    module->PublishWallpaperState();
                }
                module->TogglePopup(kWallpaperPickerPopup);
            }
        }
    };

    void DiscoverWallpapers()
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
            wallpapers_.push_back({std::string(kDefaultWallpaperId),
                                   std::string(kDefaultWallpaperUri),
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

    std::string ResolveWallpaperUri(std::string_view id_or_uri) const
    {
        if (id_or_uri.empty()) {
            return active_wallpaper_uri_;
        }
        if (id_or_uri.starts_with(kUserWallpaperPrefix)) {
            const std::string_view fname = id_or_uri.substr(kUserWallpaperPrefix.size());
            std::error_code ec;
            if (ValidUserWallpaperFilename(fname) &&
                std::filesystem::is_regular_file(UserWallpaperCacheDir() / std::string(fname),
                                                 ec)) {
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

    void ApplyWallpaperSelection(const std::string &id_or_uri, bool persist)
    {
        if (id_or_uri.starts_with(kUserWallpaperPrefix)) {
            const std::string_view fname =
                std::string_view(id_or_uri).substr(kUserWallpaperPrefix.size());
            std::error_code ec;
            if (ValidUserWallpaperFilename(fname) &&
                !std::filesystem::is_regular_file(UserWallpaperCacheDir() / std::string(fname),
                                                  ec)) {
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

    void RequestSandboxWallpaper(std::string filename)
    {
        if (!bus_.Available() || !ValidUserWallpaperFilename(filename)) {
            return;
        }
        proto::fs::OpenFd req;
        req.path = std::string(kSandboxWallpaperDir) + filename;
        req.writable = false;
        load_wp_call_ = bus_.Send(req, LoadWallpaperFdCallback{this, std::move(filename)});
    }

    void OnSandboxWallpaperLoaded(const std::string &filename, bool ok, int fd)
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

    void ConnectServices()
    {
        if (!bus_.Available()) {
            return;
        }

        proto::settings::Get wp_req;
        wp_req.key = std::string(kWallpaperKey);
        wp_get_call_ = bus_.Send(wp_req, GetWallpaperCallback{this});

        proto::settings::Get clk_req;
        clk_req.key = std::string(kShowClockKey);
        clk_get_call_ = bus_.Send(clk_req, GetClockCallback{this});

        proto::settings::WatchChanged watch;
        watch.prefix = std::string(kSettingsWatchPrefix);
        settings_sub_ = bus_.Subscribe(watch, SettingsChangedCallback{this});

        shortcut_sub_ =
            bus_.Subscribe(proto::shortcuts::WatchTriggered{}, ShortcutTriggeredCallback{this});
        shortcut_reg_call_ = bus_.Send(BuildDesktopShortcutsRequest(), IgnoreShortcutRegCallback{});
    }

    void PersistWallpaper()
    {
        if (!bus_.Available()) {
            return;
        }
        proto::settings::Set req;
        req.key = std::string(kWallpaperKey);
        req.value_json = nlohmann::json(active_wallpaper_uri_).dump();
        settings_set_call_ = bus_.Send(req, IgnoreSetCallback{});
    }

    void PersistShowClock()
    {
        if (!bus_.Available()) {
            return;
        }
        proto::settings::Set req;
        req.key = std::string(kShowClockKey);
        req.value_json = show_clock_ ? "true" : "false";
        settings_set_call_ = bus_.Send(req, IgnoreSetCallback{});
    }

    void OpenCustomWallpaperChooser()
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

    void ImportGrantedWallpaper(const proto::file_chooser::GrantedFileItem &item)
    {
        if (item.grant_id.empty()) {
            return;
        }
        proto::fs::OpenGrantedFd req;
        req.grant_id = item.grant_id;
        req.writable = false;
        open_fd_call_ = bus_.Send(req, OpenFdCallback{this});
    }

    void OnGrantedWallpaperFd(bool ok, int fd)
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

    void LaunchApp(std::string_view app_id)
    {
        if (bus_.Available()) {
            proto::apps::Launch req;
            req.app_id = std::string(app_id);
            launch_call_ = bus_.Send(req, IgnoreLaunchCallback{});
        } else if (host_ && host_->launch_app) {
            host_->launch_app(host_->context, {app_id.data(), app_id.size()});
        }
    }

    void TogglePopup(std::string_view popup_for)
    {
        if (host_ &&
            host_->struct_size >=
                offsetof(PrismHostApiV1, toggle_popup) + sizeof(host_->toggle_popup) &&
            host_->toggle_popup) {
            host_->toggle_popup(host_->context, {popup_for.data(), popup_for.size()});
        }
    }

    void SendWorkspaceCommand(std::uint32_t op, std::int32_t delta = 0, std::string_view name = {})
    {
        if (!host_ ||
            host_->struct_size <
                offsetof(PrismHostApiV1, workspace_command) + sizeof(host_->workspace_command) ||
            !host_->workspace_command) {
            return;
        }
        PrismWorkspaceCommandV1 cmd{};
        cmd.struct_size = sizeof(cmd);
        cmd.op = op;
        cmd.delta = delta;
        cmd.workspace_name = name.data();
        cmd.workspace_name_size = name.size();
        (void)host_->workspace_command(host_->context, &cmd);
    }

    void FormatClockStrings()
    {
        const auto now = std::chrono::system_clock::now();
        const std::time_t tt = std::chrono::system_clock::to_time_t(now);
        std::tm local{};
        ::localtime_r(&tt, &local);

        char tbuf[16]{};
        std::strftime(tbuf, sizeof(tbuf), "%H:%M", &local);
        clock_time_ = tbuf;

        char dbuf[48]{};
        std::strftime(dbuf, sizeof(dbuf), "%a, %b %e", &local);
        std::string date_str(dbuf);
        const auto dbl = date_str.find("  ");
        if (dbl != std::string::npos) {
            date_str.erase(dbl, 1);
        }
        clock_subtitle_ = date_str + "  \xC2\xB7  Workspace " + active_workspace_;
    }

    void UpdateClockAndSchedule()
    {
        FormatClockStrings();
        if (host_ && host_->schedule_tick) {
            const auto now = std::chrono::system_clock::now();
            const std::time_t tt = std::chrono::system_clock::to_time_t(now);
            std::tm local{};
            ::localtime_r(&tt, &local);
            const std::uint64_t secs_left =
                static_cast<std::uint64_t>(std::max(1, 60 - local.tm_sec));
            host_->schedule_tick(host_->context, secs_left * 1000000000ULL);
        }
    }

    void PublishWallpaperState()
    {
        const auto batch = writer_.Batch();
        WriteWallpaperSlots();
    }

    void WriteClockDigits()
    {
        const std::string_view t =
            clock_time_.size() >= 5 ? std::string_view(clock_time_) : std::string_view("00:00");
        writer_.SetClockH0(t.substr(0, 1));
        writer_.SetClockH1(t.substr(1, 1));
        writer_.SetClockM0(t.substr(3, 1));
        writer_.SetClockM1(t.substr(4, 1));
    }

    void PublishClockState()
    {
        const auto batch = writer_.Batch();
        writer_.SetShowClock(show_clock_);
        writer_.SetClockSubtitle(clock_subtitle_);
        WriteClockDigits();
    }

    void PublishAll()
    {
        const auto batch = writer_.Batch();
        WriteWallpaperSlots();
        writer_.SetShowClock(show_clock_);
        writer_.SetClockSubtitle(clock_subtitle_);
        WriteClockDigits();
        WriteOverviewSlots();
    }

    void WriteOverviewSlots()
    {
        const auto &ov = overview_model_.Data();
        writer_.SetOverviewActive(ov.active);
        writer_.SetOverviewWorkspaceLabel(ov.active_workspace_label);
        writer_.SetOverviewWorkspaceEmpty(ov.active_workspace_empty);
        writer_.SetStageX(ov.stage_frame_x);
        writer_.SetStageY(ov.stage_frame_y);
        writer_.SetStageW(ov.stage_frame_w);
        writer_.SetStageH(ov.stage_frame_h);
        writer_.SetStagePillY(ov.stage_pill_y);
        writer_.SetStripY(ov.strip_y);
        writer_.SetHasRightPeek(ov.right_peek.visible);
        writer_.SetRightGhostX(ov.right_ghost_x);
        writer_.SetRightGhostY(ov.right_ghost_y);
        writer_.SetRightGhostW(ov.right_ghost_w);
        writer_.SetRightGhostH(ov.right_ghost_h);

        peek_rows_.clear();
        const auto append_peek = [&](const OverviewPeekData &p) {
            if (!p.visible) {
                return;
            }
            OverviewPeekCard row{};
            row.name = p.name;
            row.x = p.x;
            row.y = p.y;
            row.w = p.w;
            row.h = p.h;
            row.empty = p.empty;
            FillMiniTiles(row, p.tiles);
            peek_rows_.push_back(row);
        };
        append_peek(ov.left_peek);
        append_peek(ov.right_peek);
        writer_.SetPeekCards(peek_rows_);

        ws_rows_.clear();
        ws_rows_.reserve(ov.workspaces.size());
        for (const auto &ws : ov.workspaces) {
            OverviewWorkspaceCard row{};
            row.name = ws.name;
            row.active = ws.active;
            row.empty = ws.empty;
            row.removable = ws.removable;
            FillMiniTiles(row, ws.tiles);
            ws_rows_.push_back(row);
        }
        writer_.SetOverviewWorkspaces(ws_rows_);
    }

    void WriteWallpaperSlots()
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

    const PrismHostApiV1 *host_{nullptr};
    StateWriter writer_;
    prism::app::MessageBus bus_;
    prism::app::CallGuard wp_get_call_;
    prism::app::CallGuard clk_get_call_;
    prism::app::CallGuard settings_set_call_;
    prism::app::CallGuard chooser_call_;
    prism::app::CallGuard open_fd_call_;
    prism::app::CallGuard persist_wp_call_;
    prism::app::CallGuard load_wp_call_;
    prism::app::CallGuard launch_call_;
    prism::app::CallGuard shortcut_reg_call_;
    prism::app::ScopedSubscription settings_sub_;
    prism::app::ScopedSubscription shortcut_sub_;
    std::filesystem::path assets_root_;
    std::vector<WallpaperItem> wallpapers_;
    std::string active_wallpaper_uri_;
    std::vector<WallpaperOption> wp_option_rows_;
    bool picker_loaded_{false};
    bool show_clock_{true};
    bool overview_active_{false};
    std::string active_workspace_{"1"};
    std::string clock_time_{"00:00"};
    std::string clock_subtitle_{"Workspace 1"};
    OverviewModel overview_model_;
    std::vector<OverviewPeekCard> peek_rows_;
    std::vector<OverviewWorkspaceCard> ws_rows_;
};

} // namespace prism::desktop

PRISM_REGISTER_MODULE(prism::desktop::DesktopModule, prism::desktop::Contract)
