#include "desktop_module.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <ctime>

namespace prism::desktop {

namespace {

constexpr std::string_view kWallpaperKey = "system.desktop.wallpaper";
constexpr std::string_view kShowClockKey = "system.desktop.show_clock";
constexpr std::string_view kSettingsWatchPrefix = "system.desktop.";
constexpr std::string_view kWallpaperPickerPopup = "wallpaper_picker";
constexpr std::string_view kSettingsAppId = "demo_settings";

std::vector<OwnedMiniTile> ConvertMiniTiles(const std::vector<MiniTileRect> &src,
                                            const prism::app::AppVisualResolver &app_visuals,
                                            double ratio, double min_px, double max_px,
                                            double min_slot_side)
{
    std::vector<OwnedMiniTile> out;
    out.reserve(src.size());
    for (std::size_t i = 0; i < src.size(); ++i) {
        OwnedMiniTile tile{};
        tile.idx = static_cast<double>(i);
        tile.x = src[i].x;
        tile.y = src[i].y;
        tile.w = src[i].w;
        tile.h = src[i].h;
        const auto visual = app_visuals.Resolve(src[i].app_id);
        const auto spec =
            prism::app::ComputeSlotIconSpec(tile.w, tile.h, ratio, min_px, max_px, min_slot_side);
        tile.icon = visual.icon;
        tile.has_icon = spec.visible && !tile.icon.empty();
        tile.icon_size = spec.icon_size;
        tile.accent_kind = static_cast<double>(visual.accent_kind);
        out.push_back(std::move(tile));
    }
    return out;
}

} // namespace

struct DesktopModule::GetWallpaperCallback {
    DesktopModule *module{nullptr};

    void operator()(prism::app::ServiceResult<proto::settings::GetReply> r) const
    {
        if (module && r.Ok() && r.value.found && !r.value.entry.value_json.empty()) {
            module->ApplyWallpaperSelection(UnwrapJsonString(r.value.entry.value_json), false);
        }
    }
};

struct DesktopModule::GetClockCallback {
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

struct DesktopModule::SettingsChangedCallback {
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

struct DesktopModule::ListAppsCallback {
    DesktopModule *module{nullptr};

    void operator()(prism::app::ServiceResult<proto::apps::ListInstalledReply> r) const
    {
        if (module && r.Ok()) {
            module->app_visuals_.SetInstalledApps(r.value.apps);
            module->snap_assist_.SetInstalledApps(r.value.apps);
            const bool snap_changed =
                module->snap_assist_.RefreshInstalledOptions(module->app_visuals_);
            const auto batch = module->writer_.Batch();
            module->WritePresetsModel();
            if (snap_changed) {
                module->WriteSnapSlots();
            }
            if (module->overview_active_) {
                module->WriteOverviewSlots();
            }
        }
    }
};

struct DesktopModule::ListPresetsCallback {
    DesktopModule *module{nullptr};

    void operator()(prism::app::ServiceResult<proto::presets::ListReply> r) const
    {
        if (module && r.Ok()) {
            module->presets_store_.SetPresets(std::move(r.value.presets));
            module->OnPresetsUpdated();
        }
    }
};

struct DesktopModule::PresetsEventCallback {
    DesktopModule *module{nullptr};

    void operator()(const proto::presets::PresetsChangedEvent &, int) const
    {
        if (module) {
            module->RefreshPresets();
        }
    }
};

struct DesktopModule::SaveDialogCallback {
    DesktopModule *module{nullptr};

    void operator()(prism::app::ServiceResult<proto::dialog::ShowReply> r) const
    {
        if (module && r.Ok() && !r.value.dismissed && r.value.action_id == "save") {
            module->CompleteSaveWorkspaceDialog(r.value);
        }
    }
};

struct DesktopModule::SavePresetCallback {
    DesktopModule *module{nullptr};
    std::string workspace_name;

    void operator()(prism::app::ServiceResult<proto::presets::SaveReply> r) const
    {
        if (module && r.Ok() && !r.value.preset.id.empty()) {
            module->SendWorkspaceCommand(PRISM_WORKSPACE_SET_PRESET_ID_V1, 0, workspace_name,
                                         r.value.preset.id);
            module->RefreshPresets();
        }
    }
};

struct DesktopModule::IgnorePresetSaveCallback {
    void operator()(prism::app::ServiceResult<proto::presets::SaveReply>) const noexcept
    {
    }
};

struct DesktopModule::IgnorePresetAckCallback {
    void operator()(prism::app::ServiceResult<proto::presets::AckReply>) const noexcept
    {
    }
};

struct DesktopModule::IgnoreSetCallback {
    void operator()(prism::app::ServiceResult<proto::settings::Set::Reply>) const noexcept
    {
    }
};

struct DesktopModule::IgnoreLaunchCallback {
    void operator()(prism::app::ServiceResult<proto::apps::LaunchReply>) const noexcept
    {
    }
};

struct DesktopModule::IgnoreShortcutRegCallback {
    void operator()(prism::app::ServiceResult<proto::shortcuts::RegisterReply>) const noexcept
    {
    }
};

struct DesktopModule::ShortcutTriggeredCallback {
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

DesktopModule::DesktopModule(const PrismHostApiV1 *host) : host_(host), writer_(host), bus_(host)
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

void DesktopModule::OnTypedAction(std::uint32_t action_id, std::span<const PrismValueV1> args)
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
        if (ActionDecoder::DecodeSelectWallpaper(args, payload) && !payload.wallpaper_id.empty()) {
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
    case LocalAction::SaveWorkspace: {
        SaveWorkspacePayload payload{};
        if (ActionDecoder::DecodeSaveWorkspace(args, payload) && !payload.name.empty()) {
            StartSaveWorkspaceDialog(payload.name);
        }
        break;
    }
    case LocalAction::ApplyPreset: {
        ApplyPresetPayload payload{};
        if (ActionDecoder::DecodeApplyPreset(args, payload) && !payload.preset_id.empty()) {
            SendWorkspaceCommand(PRISM_WORKSPACE_APPLY_PRESET_V1, 0, {}, payload.preset_id);
        }
        break;
    }
    case LocalAction::TogglePresetPin: {
        TogglePresetPinPayload payload{};
        if (ActionDecoder::DecodeTogglePresetPin(args, payload) && !payload.preset_id.empty()) {
            TogglePresetPin(payload.preset_id);
        }
        break;
    }
    case LocalAction::DeletePreset: {
        DeletePresetPayload payload{};
        if (ActionDecoder::DecodeDeletePreset(args, payload) && !payload.preset_id.empty()) {
            DeletePreset(payload.preset_id);
        }
        break;
    }
    case LocalAction::EditPresetQuery: {
        EditPresetQueryPayload payload{};
        if (ActionDecoder::DecodeEditPresetQuery(args, payload)) {
            preset_query_.assign(payload.text);
            preset_page_ = 0;
            PublishPresetFilters();
        }
        break;
    }
    case LocalAction::SetPresetFilter: {
        SetPresetFilterPayload payload{};
        if (ActionDecoder::DecodeSetPresetFilter(args, payload) && !payload.filter.empty()) {
            preset_filter_ = ParsePresetFilter(payload.filter);
            preset_page_ = 0;
            PublishPresetFilters();
        }
        break;
    }
    case LocalAction::SetPresetPage: {
        SetPresetPagePayload payload{};
        if (ActionDecoder::DecodeSetPresetPage(args, payload)) {
            SetClampedPresetPage(static_cast<int>(std::llround(payload.page)));
        }
        break;
    }
    case LocalAction::PresetPageDelta: {
        PresetPageDeltaPayload payload{};
        if (ActionDecoder::DecodePresetPageDelta(args, payload)) {
            const int step = payload.delta < 0.0 ? -1 : 1;
            SetClampedPresetPage(preset_page_ + step);
        }
        break;
    }
    case LocalAction::DismissSnapSlot: {
        DismissSnapSlotPayload payload{};
        if (ActionDecoder::DecodeDismissSnapSlot(args, payload) && payload.slot_id > 0.0) {
            SendWorkspaceCommand(PRISM_WORKSPACE_DISMISS_PLACEHOLDER_V1,
                                 static_cast<std::int32_t>(std::llround(payload.slot_id)),
                                 active_workspace_);
        }
        break;
    }
    case LocalAction::SnapRestoreNode: {
        SnapRestoreNodePayload payload{};
        if (ActionDecoder::DecodeSnapRestoreNode(args, payload) && payload.node_id > 0.0) {
            SendWorkspaceCommand(PRISM_WORKSPACE_RESTORE_NODE_V1,
                                 static_cast<std::int32_t>(std::llround(payload.slot_id)), {}, {},
                                 static_cast<std::uint64_t>(std::llround(payload.node_id)));
        }
        break;
    }
    case LocalAction::SnapLaunchApp: {
        SnapLaunchAppPayload payload{};
        if (ActionDecoder::DecodeSnapLaunchApp(args, payload) && !payload.app_id.empty()) {
            SendWorkspaceCommand(PRISM_WORKSPACE_LAUNCH_INTO_SLOT_V1,
                                 static_cast<std::int32_t>(std::llround(payload.slot_id)),
                                 active_workspace_, payload.app_id);
        }
        break;
    }
    case LocalAction::Count:
        break;
    }
}

void DesktopModule::OnServiceReply(const PrismServiceReplyV1 &reply)
{
    bus_.OnServiceReply(reply);
}

void DesktopModule::OnServiceEvent(const PrismServiceEventV1 &event)
{
    bus_.OnServiceEvent(event);
}

void DesktopModule::Tick(std::uint64_t)
{
    UpdateClockAndSchedule();
    PublishClockState();
}

void DesktopModule::LayoutState(const PrismLayoutStateV1 &state)
{
    const bool was_overview = overview_active_;
    const bool overview_changed = overview_model_.Update(state);
    const bool snap_changed = snap_assist_.Update(state, app_visuals_);
    if (!overview_changed && !snap_changed) {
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
    if (snap_changed) {
        WriteSnapSlots();
    }
    if (workspace_changed) {
        writer_.SetClockSubtitle(clock_subtitle_);
        if (clock_time_ != prev_time) {
            writer_.SetClockTime(clock_time_);
        }
    }
    if (overview_changed) {
        if (ov.active) {
            WriteOverviewSlots();
            WritePresetsModel();
        } else if (was_overview) {
            preset_query_.clear();
            preset_filter_ = PresetFilter::All;
            preset_page_ = 0;
            writer_.SetOverviewActive(false);
            writer_.SetPresetQuery(preset_query_);
            writer_.SetPresetFilter(PresetFilterToken(preset_filter_));
            writer_.SetPresetPage(0.0);
        }
    }
}

void DesktopModule::ConnectServices()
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

    presets_sub_ = bus_.Subscribe(proto::presets::WatchEvents{}, PresetsEventCallback{this});
    apps_list_call_ = bus_.Send(proto::apps::ListInstalled{}, ListAppsCallback{this});
    RefreshPresets();

    shortcut_sub_ =
        bus_.Subscribe(proto::shortcuts::WatchTriggered{}, ShortcutTriggeredCallback{this});
    shortcut_reg_call_ = bus_.Send(BuildDesktopShortcutsRequest(), IgnoreShortcutRegCallback{});
}

void DesktopModule::PersistShowClock()
{
    if (!bus_.Available()) {
        return;
    }
    proto::settings::Set req;
    req.key = std::string(kShowClockKey);
    req.value_json = show_clock_ ? "true" : "false";
    settings_set_call_ = bus_.Send(req, IgnoreSetCallback{});
}

void DesktopModule::RefreshPresets()
{
    if (!bus_.Available()) {
        return;
    }
    presets_list_call_ = bus_.Send(proto::presets::List{}, ListPresetsCallback{this});
}

void DesktopModule::OnPresetsUpdated()
{
    const int max_page = static_cast<int>(
        std::max<std::size_t>(1U, presets_store_.FilteredPageCount(preset_filter_, preset_query_)) -
        1U);
    preset_page_ = std::clamp(preset_page_, 0, max_page);

    const auto batch = writer_.Batch();
    WritePresetsModel();
    writer_.SetPresetPage(static_cast<double>(preset_page_));
    if (overview_active_) {
        WriteOverviewSlots();
    }
}

void DesktopModule::StartSaveWorkspaceDialog(std::string_view workspace_name)
{
    if (!bus_.Available()) {
        return;
    }
    auto nodes = overview_model_.CapturedNodesForWorkspace(workspace_name);
    if (nodes.empty()) {
        return;
    }
    pending_save_workspace_.assign(workspace_name);
    pending_save_nodes_ = std::move(nodes);
    const auto req =
        presets_store_.BuildSaveDialogRequest(workspace_name, bus_.ExportParentWindow());
    save_dialog_call_ = bus_.Send(req, SaveDialogCallback{this});
}

void DesktopModule::CompleteSaveWorkspaceDialog(const proto::dialog::ShowReply &reply)
{
    if (!bus_.Available() || pending_save_workspace_.empty() || pending_save_nodes_.empty()) {
        return;
    }
    std::string name;
    if (const auto it = reply.field_values.find("name"); it != reply.field_values.end()) {
        name = it->second;
    }
    bool pinned = true;
    if (const auto it = reply.checkbox_values.find("pin"); it != reply.checkbox_values.end()) {
        pinned = it->second;
    }
    const auto req = presets_store_.BuildSaveRequest(name, pinned, std::move(pending_save_nodes_));
    std::string target_ws = std::move(pending_save_workspace_);
    pending_save_workspace_.clear();
    pending_save_nodes_.clear();
    preset_save_call_ = bus_.Send(req, SavePresetCallback{this, std::move(target_ws)});
}

void DesktopModule::TogglePresetPin(std::string_view preset_id)
{
    if (!bus_.Available()) {
        return;
    }
    const auto *existing = presets_store_.FindById(preset_id);
    if (!existing) {
        return;
    }
    proto::presets::SetPinned req;
    req.id = existing->id;
    req.pinned = !existing->pinned;
    req.pin_order = existing->pin_order > 0 ? existing->pin_order : 50;
    preset_pin_call_ = bus_.Send(req, IgnorePresetSaveCallback{});
}

void DesktopModule::DeletePreset(std::string_view preset_id)
{
    if (!bus_.Available()) {
        return;
    }
    const auto *existing = presets_store_.FindById(preset_id);
    if (!existing || existing->read_only) {
        return;
    }
    proto::presets::Delete req;
    req.id = existing->id;
    preset_delete_call_ = bus_.Send(req, IgnorePresetAckCallback{});
}

void DesktopModule::SetClampedPresetPage(int target_page)
{
    const int max_page = static_cast<int>(
        std::max<std::size_t>(1U, presets_store_.FilteredPageCount(preset_filter_, preset_query_)) -
        1U);
    const int clamped = std::clamp(target_page, 0, max_page);
    if (clamped == preset_page_) {
        return;
    }
    preset_page_ = clamped;
    const auto batch = writer_.Batch();
    writer_.SetPresetPage(static_cast<double>(preset_page_));
}

void DesktopModule::PublishPresetFilters()
{
    const auto batch = writer_.Batch();
    writer_.SetPresetQuery(preset_query_);
    writer_.SetPresetFilter(PresetFilterToken(preset_filter_));
    writer_.SetPresetPage(static_cast<double>(preset_page_));
}

void DesktopModule::LaunchApp(std::string_view app_id)
{
    if (bus_.Available()) {
        proto::apps::Launch req;
        req.app_id = std::string(app_id);
        launch_call_ = bus_.Send(req, IgnoreLaunchCallback{});
    } else if (host_ && host_->launch_app) {
        host_->launch_app(host_->context, {app_id.data(), app_id.size()});
    }
}

void DesktopModule::TogglePopup(std::string_view popup_for)
{
    if (host_ &&
        host_->struct_size >=
            offsetof(PrismHostApiV1, toggle_popup) + sizeof(host_->toggle_popup) &&
        host_->toggle_popup) {
        host_->toggle_popup(host_->context, {popup_for.data(), popup_for.size()});
    }
}

void DesktopModule::SendWorkspaceCommand(std::uint32_t op, std::int32_t delta,
                                         std::string_view name, std::string_view preset_id,
                                         std::uint64_t node_id)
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
    cmd.node_id = node_id;
    cmd.workspace_name = name.data();
    cmd.workspace_name_size = name.size();
    cmd.preset_id = preset_id.data();
    cmd.preset_id_size = preset_id.size();
    (void)host_->workspace_command(host_->context, &cmd);
}

void DesktopModule::FormatClockStrings()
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

void DesktopModule::UpdateClockAndSchedule()
{
    FormatClockStrings();
    if (host_ && host_->schedule_tick) {
        const auto now = std::chrono::system_clock::now();
        const std::time_t tt = std::chrono::system_clock::to_time_t(now);
        std::tm local{};
        ::localtime_r(&tt, &local);
        const std::uint64_t secs_left = static_cast<std::uint64_t>(std::max(1, 60 - local.tm_sec));
        host_->schedule_tick(host_->context, secs_left * 1000000000ULL);
    }
}

void DesktopModule::PublishClockState()
{
    const auto batch = writer_.Batch();
    writer_.SetShowClock(show_clock_);
    writer_.SetClockSubtitle(clock_subtitle_);
    writer_.SetClockTime(clock_time_);
}

void DesktopModule::PublishAll()
{
    const auto batch = writer_.Batch();
    WriteWallpaperSlots();
    writer_.SetShowClock(show_clock_);
    writer_.SetClockSubtitle(clock_subtitle_);
    writer_.SetClockTime(clock_time_);
    writer_.SetPresetQuery(preset_query_);
    writer_.SetPresetFilter(PresetFilterToken(preset_filter_));
    writer_.SetPresetPage(static_cast<double>(preset_page_));
    WriteOverviewSlots();
    WritePresetsModel();
    WriteSnapSlots();
}

void DesktopModule::WriteSnapSlots()
{
    const auto &slots = snap_assist_.Slots();
    snap_slots_buf_.clear();
    snap_slots_buf_.reserve(slots.size());
    for (const auto &slot : slots) {
        snap_slots_buf_.push_back(slot.AsView());
    }
    writer_.SetSnapSlots(snap_slots_buf_);
}

void DesktopModule::WritePresetsModel()
{
    preset_cards_owned_ = presets_store_.BuildCards(overview_model_.Data(), app_visuals_);
    preset_cards_buf_.clear();
    preset_cards_buf_.reserve(preset_cards_owned_.size());
    for (const auto &card : preset_cards_owned_) {
        preset_cards_buf_.push_back(card.AsView());
    }
    writer_.Presets().ReplaceAll(preset_cards_buf_);
}

void DesktopModule::AppendPeekRow(const OverviewPeekData &p)
{
    if (!p.visible) {
        return;
    }
    OwnedPeekRow row{};
    row.name = p.name;
    row.x = p.x;
    row.y = p.y;
    row.w = p.w;
    row.h = p.h;
    row.empty = p.empty;
    row.owned_tiles = ConvertMiniTiles(p.tiles, app_visuals_, 0.28, 16.0, 32.0, 26.0);
    peek_owned_.push_back(std::move(row));
}

void DesktopModule::WriteOverviewSlots()
{
    const auto &ov = overview_model_.Data();
    const std::string active_label = presets_store_.FormatWorkspaceLabel(
        ov.active_workspace_name, ov.active_workspace_preset_id);

    writer_.SetOverviewActive(ov.active);
    writer_.SetOverviewWorkspaceName(ov.active_workspace_name);
    writer_.SetOverviewWorkspaceLabel(active_label);
    writer_.SetOverviewWorkspaceEmpty(ov.active_workspace_empty);
    writer_.SetOverviewWorkspaceCanSave(ov.active_workspace_can_save);
    writer_.SetSearchY(ov.search_y);
    writer_.SetStageX(ov.stage_frame_x);
    writer_.SetStageY(ov.stage_frame_y);
    writer_.SetStageW(ov.stage_frame_w);
    writer_.SetStageH(ov.stage_frame_h);
    writer_.SetStagePillY(ov.stage_pill_y);
    writer_.SetStripY(ov.strip_y);
    writer_.SetBandY(ov.band_y);
    writer_.SetHasRightPeek(ov.right_peek.visible);
    writer_.SetRightGhostX(ov.right_ghost_x);
    writer_.SetRightGhostY(ov.right_ghost_y);
    writer_.SetRightGhostW(ov.right_ghost_w);
    writer_.SetRightGhostH(ov.right_ghost_h);

    peek_owned_.clear();
    AppendPeekRow(ov.left_peek);
    AppendPeekRow(ov.right_peek);
    peek_buf_.clear();
    peek_buf_.reserve(peek_owned_.size());
    for (const auto &row : peek_owned_) {
        peek_buf_.push_back(row.AsView());
    }
    writer_.Peeks().ReplaceAll(peek_buf_);

    ws_owned_.clear();
    ws_owned_.reserve(ov.workspaces.size());
    for (const auto &ws : ov.workspaces) {
        OwnedWorkspaceRow row{};
        row.name = ws.name;
        row.title = presets_store_.FormatWorkspaceLabel(ws.name, ws.preset_id);
        row.preset_id = ws.preset_id;
        row.active = ws.active;
        row.empty = ws.empty;
        row.removable = ws.removable;
        row.can_save = ws.can_save;
        row.owned_tiles = ConvertMiniTiles(ws.tiles, app_visuals_, 0.48, 8.0, 14.0, 12.0);
        ws_owned_.push_back(std::move(row));
    }
    ws_buf_.clear();
    ws_buf_.reserve(ws_owned_.size());
    for (const auto &row : ws_owned_) {
        ws_buf_.push_back(row.AsView());
    }
    writer_.Workspaces().ReplaceAll(ws_buf_);
}

} // namespace prism::desktop
