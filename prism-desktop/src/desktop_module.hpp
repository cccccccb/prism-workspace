#pragma once

#include "desktop_contract.hpp"
#include "desktop_presets.hpp"
#include "overview_model.hpp"
#include "snap_assist_model.hpp"
#include "wallpaper_helpers.hpp"

#include "prism/app/app_visuals.hpp"
#include "prism/app/message_bus.hpp"
#include "prism/contracts/app_control.h"
#include "prism/protocols/apps.hpp"
#include "prism/protocols/dialog.hpp"
#include "prism/protocols/file_chooser.hpp"
#include "prism/protocols/fs.hpp"
#include "prism/protocols/presets.hpp"
#include "prism/protocols/settings.hpp"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace prism::desktop {

struct OwnedMiniTile {
    double idx{0.0};
    double x{0.0};
    double y{0.0};
    double w{0.0};
    double h{0.0};
    std::string icon;
    bool has_icon{false};
    double icon_size{0.0};
    double accent_kind{0.0};
};

struct OwnedWorkspaceRow {
    std::string name;
    std::string title;
    std::string preset_id;
    bool active{false};
    bool empty{true};
    bool removable{false};
    bool can_save{false};
    std::vector<OwnedMiniTile> owned_tiles;
    mutable std::vector<MiniTile> tiles_view;

    OverviewWorkspaceCard AsView() const
    {
        tiles_view.clear();
        tiles_view.reserve(owned_tiles.size());
        for (const auto &t : owned_tiles) {
            MiniTile v{};
            v.idx = t.idx;
            v.x = t.x;
            v.y = t.y;
            v.w = t.w;
            v.h = t.h;
            v.icon = t.icon;
            v.has_icon = t.has_icon;
            v.icon_size = t.icon_size;
            v.accent_kind = t.accent_kind;
            tiles_view.push_back(v);
        }
        OverviewWorkspaceCard out{};
        out.name = name;
        out.title = title;
        out.preset_id = preset_id;
        out.active = active;
        out.empty = empty;
        out.removable = removable;
        out.can_save = can_save;
        out.tiles = tiles_view;
        return out;
    }
};

struct OwnedPeekRow {
    std::string name;
    double x{0.0};
    double y{0.0};
    double w{0.0};
    double h{0.0};
    bool empty{true};
    std::vector<OwnedMiniTile> owned_tiles;
    mutable std::vector<MiniTile> tiles_view;

    OverviewPeekCard AsView() const
    {
        tiles_view.clear();
        tiles_view.reserve(owned_tiles.size());
        for (const auto &t : owned_tiles) {
            MiniTile v{};
            v.idx = t.idx;
            v.x = t.x;
            v.y = t.y;
            v.w = t.w;
            v.h = t.h;
            v.icon = t.icon;
            v.has_icon = t.has_icon;
            v.icon_size = t.icon_size;
            v.accent_kind = t.accent_kind;
            tiles_view.push_back(v);
        }
        OverviewPeekCard out{};
        out.name = name;
        out.x = x;
        out.y = y;
        out.w = w;
        out.h = h;
        out.empty = empty;
        out.tiles = tiles_view;
        return out;
    }
};

class DesktopModule {
public:
    explicit DesktopModule(const PrismHostApiV1 *host);

    void OnTypedAction(std::uint32_t action_id, std::span<const PrismValueV1> args);
    void OnServiceReply(const PrismServiceReplyV1 &reply);
    void OnServiceEvent(const PrismServiceEventV1 &event);
    void Tick(std::uint64_t);
    void LayoutState(const PrismLayoutStateV1 &state);

private:
    struct WallpaperItem {
        std::string id;
        std::string uri;
        std::string thumb_uri;
    };

    struct GetWallpaperCallback;
    struct GetClockCallback;
    struct SettingsChangedCallback;
    struct ListAppsCallback;
    struct ListPresetsCallback;
    struct PresetsEventCallback;
    struct SaveDialogCallback;
    struct SavePresetCallback;
    struct IgnorePresetSaveCallback;
    struct IgnorePresetAckCallback;
    struct ChooserCallback;
    struct OpenFdCallback;
    struct PersistWallpaperFdCallback;
    struct LoadWallpaperFdCallback;
    struct IgnoreSetCallback;
    struct IgnoreLaunchCallback;
    struct IgnoreShortcutRegCallback;
    struct ShortcutTriggeredCallback;

    void ConnectServices();
    void DiscoverWallpapers();
    std::string ResolveWallpaperUri(std::string_view id_or_uri) const;
    void ApplyWallpaperSelection(const std::string &id_or_uri, bool persist);
    void RequestSandboxWallpaper(std::string filename);
    void OnSandboxWallpaperLoaded(const std::string &filename, bool ok, int fd);
    void PersistWallpaper();
    void PersistShowClock();
    void OpenCustomWallpaperChooser();
    void ImportGrantedWallpaper(const proto::file_chooser::GrantedFileItem &item);
    void OnGrantedWallpaperFd(bool ok, int fd);
    void PublishWallpaperState();
    void WriteWallpaperSlots();

    void RefreshPresets();
    void OnPresetsUpdated();
    void StartSaveWorkspaceDialog(std::string_view workspace_name);
    void CompleteSaveWorkspaceDialog(const proto::dialog::ShowReply &reply);
    void TogglePresetPin(std::string_view preset_id);
    void DeletePreset(std::string_view preset_id);
    void SetClampedPresetPage(int target_page);
    void PublishPresetFilters();

    void LaunchApp(std::string_view app_id);
    void TogglePopup(std::string_view popup_for);
    void SendWorkspaceCommand(std::uint32_t op, std::int32_t delta = 0, std::string_view name = {},
                              std::string_view preset_id = {}, std::uint64_t node_id = 0U);
    void FormatClockStrings();
    void UpdateClockAndSchedule();
    void PublishClockState();
    void PublishAll();
    void WritePresetsModel();
    void WriteSnapSlots();
    void AppendPeekRow(const OverviewPeekData &p);
    void WriteOverviewSlots();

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
    prism::app::CallGuard apps_list_call_;
    prism::app::CallGuard shortcut_reg_call_;
    prism::app::CallGuard presets_list_call_;
    prism::app::CallGuard save_dialog_call_;
    prism::app::CallGuard preset_save_call_;
    prism::app::CallGuard preset_pin_call_;
    prism::app::CallGuard preset_delete_call_;
    prism::app::ScopedSubscription settings_sub_;
    prism::app::ScopedSubscription presets_sub_;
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

    std::string preset_query_;
    PresetFilter preset_filter_{PresetFilter::All};
    int preset_page_{0};
    std::string pending_save_workspace_;
    std::vector<proto::presets::PresetNode> pending_save_nodes_;

    OverviewModel overview_model_;
    SnapAssistModel snap_assist_;
    prism::app::AppVisualResolver app_visuals_;
    DesktopPresetsStore presets_store_;
    std::vector<SnapAssistSlot> snap_slots_buf_;
    std::vector<OwnedPeekRow> peek_owned_;
    std::vector<OverviewPeekCard> peek_buf_;
    std::vector<OwnedWorkspaceRow> ws_owned_;
    std::vector<OverviewWorkspaceCard> ws_buf_;
    std::vector<OwnedPresetCard> preset_cards_owned_;
    std::vector<PresetBlueprintCard> preset_cards_buf_;
};

} // namespace prism::desktop
