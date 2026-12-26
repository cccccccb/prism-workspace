#include "dock_module.hpp"

#include "prism/app/module_support.hpp"
#include "prism/contracts/launch.hpp"

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdio>
#include <set>

namespace prism::dock {

struct DockModule::ListAppsCallback {
    DockModule *module{nullptr};

    void operator()(prism::app::ServiceResult<proto::apps::ListInstalledReply> r) const
    {
        if (module && r.Ok()) {
            module->catalog_.SetInstalledApps(r.value.apps);
            const auto batch = module->writer_.Batch();
            module->WriteCatalogModel();
            module->WriteActiveAppsModel();
            module->WritePresetsModel();
        }
    }
};

struct DockModule::ListPresetsCallback {
    DockModule *module{nullptr};

    void operator()(prism::app::ServiceResult<proto::presets::ListReply> r) const
    {
        if (module && r.Ok()) {
            module->workspace_tracker_.SetPresets(std::move(r.value.presets));
            const auto batch = module->writer_.Batch();
            module->WritePresetsModel();
            module->ReportWindowAnchors();
        }
    }
};

struct DockModule::PresetsEventCallback {
    DockModule *module{nullptr};

    void operator()(const proto::presets::PresetsChangedEvent &, int) const
    {
        if (module) {
            module->RefreshPresets();
        }
    }
};

struct DockModule::ListShellCallback {
    DockModule *module{nullptr};

    void operator()(prism::app::ServiceResult<proto::shell::ListItemsReply> r) const
    {
        if (module && r.Ok()) {
            module->shell_.ResetItems(r.value.items);
            module->PublishShellSlots();
            module->ReportWindowAnchors();
        }
    }
};

struct DockModule::SlotEventCallback {
    DockModule *module{nullptr};

    void operator()(const proto::shell::SlotEvent &ev, int) const
    {
        if (module) {
            module->OnSlotEvent(ev);
        }
    }
};

struct DockModule::SettingsChangedCallback {
    DockModule *module{nullptr};

    void operator()(const proto::settings::ChangedEvent &ev, int) const
    {
        if (!module) {
            return;
        }
        if (ev.key == kSchemeSettingKey) {
            const auto parsed = nlohmann::json::parse(ev.value_json, nullptr, false);
            if (!parsed.is_discarded() && parsed.is_string()) {
                (void)prism::app::SelectColorScheme(module->host_, parsed.get<std::string>());
            }
        } else if (ev.key == kDndSettingKey) {
            const auto parsed = nlohmann::json::parse(ev.value_json, nullptr, false);
            if (!parsed.is_discarded() && parsed.is_boolean()) {
                module->dnd_enabled_ = parsed.get<bool>();
            }
        }
    }
};

struct DockModule::NoopShortcutRegCallback {
    void operator()(prism::app::ServiceResult<proto::shortcuts::RegisterReply>) const noexcept
    {
    }
};

struct DockModule::ShortcutTriggeredCallback {
    DockModule *module{nullptr};

    void operator()(const proto::shortcuts::TriggeredEvent &ev, int) const
    {
        if (module) {
            module->OnShortcutTriggered(ev);
        }
    }
};

DockModule::DockModule(const PrismHostApiV1 *host) : host_(host), writer_(host), bus_(host)
{
    if (host_ &&
        host_->struct_size >=
            offsetof(PrismHostApiV1, subscribe_instances) + sizeof(host_->subscribe_instances) &&
        host_->subscribe_instances) {
        host_->subscribe_instances(host_->context);
    }
    if (host_ &&
        host_->struct_size >=
            offsetof(PrismHostApiV1, subscribe_layout) + sizeof(host_->subscribe_layout) &&
        host_->subscribe_layout) {
        host_->subscribe_layout(host_->context, 1U);
    }

    ConnectServices();
    PublishAll();
}

void DockModule::OnTypedAction(std::uint32_t action_id, std::span<const PrismValueV1> args)
{
    switch (static_cast<LocalAction>(action_id)) {
    case LocalAction::LaunchApp: {
        LaunchAppPayload payload{};
        if (Contract::Decoder::DecodeLaunchApp(args, payload)) {
            LaunchById(payload.app_id);
        }
        break;
    }
    case LocalAction::FocusWindow: {
        FocusWindowPayload payload{};
        if (Contract::Decoder::DecodeFocusWindow(args, payload) && payload.node_id > 0.0) {
            TogglePopup("");
            HandleWindowClick(static_cast<std::uint64_t>(std::llround(payload.node_id)));
        }
        break;
    }
    case LocalAction::ApplyPreset: {
        ApplyPresetPayload payload{};
        if (Contract::Decoder::DecodeApplyPreset(args, payload) && !payload.preset_id.empty()) {
            TogglePopup("");
            SendApplyPreset(payload.preset_id);
        }
        break;
    }
    case LocalAction::OpenAppCenter:
        RefreshInstalledApps();
        PublishCatalog();
        break;
    case LocalAction::OpenWorkspaces:
        TogglePopup("");
        ToggleWorkspaceOverview();
        break;
    case LocalAction::OpenAiLens:
        PublishAiLens();
        break;
    case LocalAction::EditAppSearch: {
        EditAppSearchPayload payload{};
        if (Contract::Decoder::DecodeEditAppSearch(args, payload)) {
            app_search_query_.assign(payload.text);
            const auto batch = writer_.Batch();
            writer_.SetAppSearchQuery(app_search_query_);
        }
        break;
    }
    case LocalAction::EditAiQuery: {
        EditAiQueryPayload payload{};
        if (Contract::Decoder::DecodeEditAiQuery(args, payload)) {
            ai_query_.assign(payload.text);
            PublishAiLens();
        }
        break;
    }
    case LocalAction::RunAiAction: {
        RunAiActionPayload payload{};
        if (Contract::Decoder::DecodeRunAiAction(args, payload)) {
            HandleAiAction(payload.action_id);
        }
        break;
    }
    case LocalAction::ClickMatrixItem: {
        ClickMatrixItemPayload payload{};
        if (Contract::Decoder::DecodeClickMatrixItem(args, payload)) {
            InvokeShellAction(payload.item_id, payload.item_id, "click", {});
        }
        break;
    }
    case LocalAction::PageMatrix: {
        PageMatrixPayload payload{};
        if (Contract::Decoder::DecodePageMatrix(args, payload)) {
            HandlePageMatrix(payload.delta);
        }
        break;
    }
    case LocalAction::OpenRightPanel: {
        OpenRightPanelPayload payload{};
        if (Contract::Decoder::DecodeOpenRightPanel(args, payload)) {
            HandleOpenRightPanel(payload.item_id);
        }
        break;
    }
    case LocalAction::PanelHeaderAction:
        if (!active_panel_item_id_.empty() && !active_header_action_id_.empty()) {
            InvokeShellAction(active_panel_item_id_, active_header_action_id_, "header_action", {});
        }
        break;
    case LocalAction::PanelFooterAction:
        if (!active_panel_item_id_.empty() && !active_footer_action_id_.empty()) {
            InvokeShellAction(active_panel_item_id_, active_footer_action_id_, "footer_action", {});
        }
        break;
    case LocalAction::PanelPage: {
        PanelPagePayload payload{};
        if (Contract::Decoder::DecodePanelPage(args, payload) && !active_panel_item_id_.empty()) {
            InvokeShellAction(active_panel_item_id_, {}, "page", payload.direction);
        }
        break;
    }
    case LocalAction::PanelClick: {
        PanelClickPayload payload{};
        if (Contract::Decoder::DecodePanelClick(args, payload) && !active_panel_item_id_.empty()) {
            InvokeShellAction(active_panel_item_id_, payload.control_id, "click", {});
        }
        break;
    }
    case LocalAction::PanelOption: {
        PanelOptionPayload payload{};
        if (Contract::Decoder::DecodePanelOption(args, payload) && !active_panel_item_id_.empty()) {
            InvokeShellAction(active_panel_item_id_, payload.control_id, "option",
                              payload.option_id);
        }
        break;
    }
    case LocalAction::PanelSlider: {
        PanelSliderPayload payload{};
        if (Contract::Decoder::DecodePanelSlider(args, payload) && !active_panel_item_id_.empty()) {
            char buf[32]{};
            std::snprintf(buf, sizeof(buf), "%.1f", payload.value);
            InvokeShellAction(active_panel_item_id_, payload.control_id, "slider", buf);
        }
        break;
    }
    case LocalAction::Count:
        break;
    }
}

void DockModule::InstanceEvent(const PrismInstanceEventV1 &event)
{
    if (event.change == 0) {
        catalog_.ClearRunningInstances();
    } else if (event.change == 1) {
        catalog_.UpsertRunningInstance(event.instance_id,
                                       std::string(event.app_id.data, event.app_id.size));
    } else if (event.change == 2) {
        catalog_.RemoveRunningInstance(event.instance_id);
    }
}

void DockModule::LaunchEvent(const PrismLaunchEventV1 &event)
{
    const std::string_view app(event.app_id.data, event.app_id.size);
    using prism::contracts::LaunchMilestone;
    const auto ms = static_cast<LaunchMilestone>(event.milestone);
    if (event.error_code || ms == LaunchMilestone::Failed || ms == LaunchMilestone::Exited ||
        ms == LaunchMilestone::Activated || ms == LaunchMilestone::FirstPresented) {
        catalog_.SetLaunching(app, false);
    }
}

void DockModule::OnServiceReply(const PrismServiceReplyV1 &reply)
{
    bus_.OnServiceReply(reply);
}

void DockModule::OnServiceEvent(const PrismServiceEventV1 &event)
{
    bus_.OnServiceEvent(event);
}

void DockModule::LayoutState(const PrismLayoutStateV1 &state)
{
    const LayoutSyncDelta delta = workspace_tracker_.UpdateLayout(state);
    if (!delta.overview_changed && !delta.presets_changed && !delta.active_apps_changed &&
        !delta.output_changed) {
        return;
    }

    const auto batch = writer_.Batch();
    if (delta.overview_changed) {
        writer_.SetOverviewActive(workspace_tracker_.OverviewActive());
    }
    if (delta.presets_changed) {
        WritePresetsModel();
    }
    if (delta.active_apps_changed) {
        WriteActiveAppsModel();
    }
    if (delta.active_apps_changed || delta.presets_changed || delta.output_changed) {
        ReportWindowAnchors();
    }
}

void DockModule::ConnectServices()
{
    if (!bus_.Available()) {
        return;
    }

    RefreshInstalledApps();
    RefreshPresets();

    presets_sub_ = bus_.Subscribe(proto::presets::WatchEvents{}, PresetsEventCallback{this});

    proto::settings::WatchChanged sys_watch;
    sys_watch.prefix = "system.";
    scheme_sub_ = bus_.Subscribe(sys_watch, SettingsChangedCallback{this});

    proto::shell::WatchSlot slot_watch;
    slot_watch.slot_mask = DockShellModel::kDockSlotMask;
    slot_sub_ = bus_.Subscribe(slot_watch, SlotEventCallback{this});

    proto::shell::ListItems list_req;
    list_req.slot_mask = DockShellModel::kDockSlotMask;
    shell_list_call_ = bus_.Send(list_req, ListShellCallback{this});

    shortcut_sub_ =
        bus_.Subscribe(proto::shortcuts::WatchTriggered{}, ShortcutTriggeredCallback{this});
    shortcut_reg_call_ = bus_.Send(BuildDockShortcutsRequest(), NoopShortcutRegCallback{});
}

void DockModule::OnShortcutTriggered(const proto::shortcuts::TriggeredEvent &ev)
{
    if (ev.shortcut_id == kShortcutAiLens) {
        PublishAiLens();
        TogglePopup(kPopupAiLens);
    } else if (ev.shortcut_id == kShortcutAppCenter) {
        RefreshInstalledApps();
        PublishCatalog();
        TogglePopup(kPopupAppCenter);
    }
}

void DockModule::RefreshInstalledApps()
{
    if (!bus_.Available()) {
        return;
    }
    apps_call_ = bus_.Send(proto::apps::ListInstalled{}, ListAppsCallback{this});
}

void DockModule::RefreshPresets()
{
    if (!bus_.Available()) {
        return;
    }
    presets_list_call_ = bus_.Send(proto::presets::List{}, ListPresetsCallback{this});
}

void DockModule::LaunchById(std::string_view app_id)
{
    if (!host_ || !host_->launch_app || app_id.empty()) {
        return;
    }
    const std::uint64_t req_id = host_->launch_app(host_->context, {app_id.data(), app_id.size()});
    if (req_id != 0U) {
        catalog_.SetLaunching(app_id, true);
    }
}

void DockModule::TogglePopup(std::string_view popup_for)
{
    if (host_ &&
        host_->struct_size >=
            offsetof(PrismHostApiV1, toggle_popup) + sizeof(host_->toggle_popup) &&
        host_->toggle_popup) {
        host_->toggle_popup(host_->context, {popup_for.data(), popup_for.size()});
    }
}

void DockModule::SubmitWorkspaceCommand(const PrismWorkspaceCommandV1 &cmd)
{
    if (!host_ ||
        host_->struct_size <
            offsetof(PrismHostApiV1, workspace_command) + sizeof(host_->workspace_command) ||
        !host_->workspace_command) {
        return;
    }
    (void)host_->workspace_command(host_->context, &cmd);
}

void DockModule::ToggleWorkspaceOverview()
{
    PrismWorkspaceCommandV1 cmd{};
    cmd.struct_size = sizeof(cmd);
    cmd.op = PRISM_WORKSPACE_TOGGLE_OVERVIEW_V1;
    SubmitWorkspaceCommand(cmd);
}

void DockModule::HandleWindowClick(std::uint64_t node_id)
{
    PrismWorkspaceCommandV1 cmd{};
    cmd.struct_size = sizeof(cmd);
    cmd.node_id = node_id;

    const ActiveWindowInfo *win = workspace_tracker_.FindWindow(node_id);
    if (win && win->minimized) {
        cmd.op = PRISM_WORKSPACE_RESTORE_NODE_V1;
    } else if (win && win->focused) {
        cmd.op = PRISM_WORKSPACE_MINIMIZE_NODE_V1;
    } else {
        cmd.op = PRISM_WORKSPACE_FOCUS_NODE_V1;
    }
    SubmitWorkspaceCommand(cmd);
}

void DockModule::ReportWindowAnchors()
{
    const auto &wins = workspace_tracker_.ActiveWindows();
    const auto matrix = shell_.BuildMatrixPage(matrix_page_);

    DockAnchorLayoutMetrics metrics{};
    metrics.output_bounds = workspace_tracker_.OutputBounds();
    metrics.left_plugin_count = left_owned_.size();
    metrics.preset_strip_count = workspace_tracker_.DockStripPresetCount();
    metrics.active_app_count = wins.size();
    metrics.matrix_cols = matrix.row0.size();
    metrics.has_matrix_pages = matrix.page_count > 1U;
    metrics.right_standalone_count = right_panel_owned_.size();

    const auto rects = ComputeDockAppAnchors(metrics);
    std::set<std::uint64_t> live_ids;
    for (std::size_t i = 0; i < wins.size() && i < rects.size(); ++i) {
        const std::uint64_t nid = wins[i].node_id;
        live_ids.insert(nid);

        const auto prev = reported_anchors_.find(nid);
        const bool changed = prev == reported_anchors_.end() ||
                             std::abs(prev->second.x - rects[i].x) >= 1.0 ||
                             std::abs(prev->second.y - rects[i].y) >= 1.0 ||
                             std::abs(prev->second.width - rects[i].width) >= 1.0 ||
                             std::abs(prev->second.height - rects[i].height) >= 1.0;
        if (!changed) {
            continue;
        }

        reported_anchors_.insert_or_assign(nid, rects[i]);
        PrismWorkspaceCommandV1 cmd{};
        cmd.struct_size = sizeof(cmd);
        cmd.op = PRISM_WORKSPACE_SET_WINDOW_ANCHOR_V1;
        cmd.node_id = nid;
        cmd.anchor_rect = rects[i];
        SubmitWorkspaceCommand(cmd);
    }

    for (auto it = reported_anchors_.begin(); it != reported_anchors_.end();) {
        if (!live_ids.contains(it->first)) {
            it = reported_anchors_.erase(it);
        } else {
            ++it;
        }
    }
}

void DockModule::SendApplyPreset(std::string_view preset_id)
{
    PrismWorkspaceCommandV1 cmd{};
    cmd.struct_size = sizeof(cmd);
    cmd.op = PRISM_WORKSPACE_APPLY_PRESET_V1;
    cmd.preset_id = preset_id.data();
    cmd.preset_id_size = preset_id.size();
    SubmitWorkspaceCommand(cmd);
}

void DockModule::PublishAll()
{
    const auto batch = writer_.Batch();
    WritePresetsModel();
    WriteActiveAppsModel();
    WriteCatalogModel();
    writer_.SetAppSearchQuery(app_search_query_);
    writer_.SetOverviewActive(workspace_tracker_.OverviewActive());
    WriteAiLens();
    WriteShellSlots();
}

void DockModule::WritePresetsModel()
{
    const auto &src = workspace_tracker_.Presets();
    presets_owned_.clear();
    presets_owned_.reserve(src.size());
    for (std::size_t i = 0; i < src.size(); ++i) {
        const auto &p = src[i];
        presets_owned_.push_back(MakeOwnedPreset(p, catalog_, workspace_tracker_.IsPresetOpen(p.id),
                                                 workspace_tracker_.IsPresetActive(p.id), i));
    }
    presets_buf_.clear();
    presets_buf_.reserve(presets_owned_.size());
    for (const auto &entry : presets_owned_) {
        presets_buf_.push_back(entry.AsView());
    }
    writer_.Presets().ReplaceAll(presets_buf_);
}

void DockModule::WriteActiveAppsModel()
{
    const auto &wins = workspace_tracker_.ActiveWindows();
    active_apps_owned_.clear();
    active_apps_owned_.reserve(wins.size());
    for (const auto &win : wins) {
        const auto resolved = catalog_.ResolveOne(win.app_id);
        OwnedActiveAppEntry entry{};
        entry.node_id = win.node_id;
        entry.app_id = win.app_id;
        entry.name = !win.title.empty() ? win.title : resolved.name;
        entry.icon = resolved.icon;
        entry.accent_kind = resolved.accent_kind;
        entry.focused = win.focused;
        entry.minimized = win.minimized;
        active_apps_owned_.push_back(std::move(entry));
    }
    active_apps_buf_.clear();
    active_apps_buf_.reserve(active_apps_owned_.size());
    for (const auto &entry : active_apps_owned_) {
        active_apps_buf_.push_back(entry.AsView());
    }
    writer_.ActiveApps().ReplaceAll(active_apps_buf_);
}

void DockModule::WriteCatalogModel()
{
    catalog_owned_.clear();
    for (const auto &info : catalog_.BuildCatalogEntries()) {
        catalog_owned_.push_back(MakeOwnedApp(info));
    }
    catalog_buf_.clear();
    catalog_buf_.reserve(catalog_owned_.size());
    for (const auto &entry : catalog_owned_) {
        catalog_buf_.push_back(entry.AsView());
    }
    writer_.Catalog().ReplaceAll(catalog_buf_);
}

void DockModule::PublishCatalog()
{
    const auto batch = writer_.Batch();
    WriteCatalogModel();
    writer_.SetAppSearchQuery(app_search_query_);
}

} // namespace prism::dock
