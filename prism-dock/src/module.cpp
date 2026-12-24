#include "dock_contract.hpp"
#include "dock_models.hpp"
#include "dock_shortcuts.hpp"
#include "dock_view_buffers.hpp"

#include "prism/app/message_bus.hpp"
#include "prism/app/module_adapter.hpp"
#include "prism/app/module_support.hpp"
#include "prism/contracts/launch.hpp"
#include "prism/protocols/apps.hpp"
#include "prism/protocols/settings.hpp"
#include "prism/protocols/shell.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <dlfcn.h>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace prism::dock {

class DockModule {
public:
    explicit DockModule(const PrismHostApiV1 *host) : host_(host), writer_(host), bus_(host)
    {
        catalog_.LoadDefaultPins(ResolveDefaultPinsPath());

        if (host_ &&
            host_->struct_size >= offsetof(PrismHostApiV1, subscribe_instances) +
                                      sizeof(host_->subscribe_instances) &&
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

    void OnTypedAction(std::uint32_t action_id, std::span<const PrismValueV1> args)
    {
        switch (static_cast<LocalAction>(action_id)) {
        case LocalAction::LaunchApp: {
            LaunchAppPayload payload{};
            if (Contract::Decoder::DecodeLaunchApp(args, payload)) {
                LaunchById(payload.app_id);
            }
            break;
        }
        case LocalAction::TogglePin: {
            TogglePinPayload payload{};
            if (Contract::Decoder::DecodeTogglePin(args, payload)) {
                (void)catalog_.TogglePin(payload.app_id);
                PersistPinnedApps();
                PublishApps();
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
                PublishCatalog();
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
                InvokeShellAction(active_panel_item_id_, active_header_action_id_, "header_action",
                                  {});
            }
            break;
        case LocalAction::PanelFooterAction:
            if (!active_panel_item_id_.empty() && !active_footer_action_id_.empty()) {
                InvokeShellAction(active_panel_item_id_, active_footer_action_id_, "footer_action",
                                  {});
            }
            break;
        case LocalAction::PanelPage: {
            PanelPagePayload payload{};
            if (Contract::Decoder::DecodePanelPage(args, payload) &&
                !active_panel_item_id_.empty()) {
                InvokeShellAction(active_panel_item_id_, {}, "page", payload.direction);
            }
            break;
        }
        case LocalAction::PanelClick: {
            PanelClickPayload payload{};
            if (Contract::Decoder::DecodePanelClick(args, payload) &&
                !active_panel_item_id_.empty()) {
                InvokeShellAction(active_panel_item_id_, payload.control_id, "click", {});
            }
            break;
        }
        case LocalAction::PanelOption: {
            PanelOptionPayload payload{};
            if (Contract::Decoder::DecodePanelOption(args, payload) &&
                !active_panel_item_id_.empty()) {
                InvokeShellAction(active_panel_item_id_, payload.control_id, "option",
                                  payload.option_id);
            }
            break;
        }
        case LocalAction::PanelSlider: {
            PanelSliderPayload payload{};
            if (Contract::Decoder::DecodePanelSlider(args, payload) &&
                !active_panel_item_id_.empty()) {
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

    void InstanceEvent(const PrismInstanceEventV1 &event)
    {
        if (event.change == 0) {
            catalog_.ClearRunningInstances();
        } else if (event.change == 1) {
            catalog_.UpsertRunningInstance(event.instance_id,
                                           std::string(event.app_id.data, event.app_id.size));
        } else if (event.change == 2) {
            catalog_.RemoveRunningInstance(event.instance_id);
        }
        PublishApps();
    }

    void LaunchEvent(const PrismLaunchEventV1 &event)
    {
        const std::string_view app(event.app_id.data, event.app_id.size);
        using prism::contracts::LaunchMilestone;
        const auto ms = static_cast<LaunchMilestone>(event.milestone);
        if (event.error_code || ms == LaunchMilestone::Failed || ms == LaunchMilestone::Exited ||
            ms == LaunchMilestone::Activated || ms == LaunchMilestone::FirstPresented) {
            catalog_.SetLaunching(app, false);
            PublishApps();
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

    void LayoutState(const PrismLayoutStateV1 &state)
    {
        const std::size_t min_size =
            offsetof(PrismLayoutStateV1, overview_active) + sizeof(state.overview_active);
        if (state.struct_size < min_size) {
            return;
        }
        const bool next = (state.overview_active != 0U);
        if (next != overview_active_) {
            overview_active_ = next;
            const auto batch = writer_.Batch();
            writer_.SetOverviewActive(overview_active_);
        }
    }

private:
    struct ListAppsCallback {
        DockModule *module{nullptr};

        void operator()(prism::app::ServiceResult<proto::apps::ListInstalledReply> r) const
        {
            if (module && r.Ok()) {
                module->catalog_.SetInstalledApps(r.value.apps);
                module->PublishApps();
                module->PublishCatalog();
            }
        }
    };

    struct GetPinsCallback {
        DockModule *module{nullptr};

        void operator()(prism::app::ServiceResult<proto::settings::GetReply> r) const
        {
            if (!module || !r.Ok() || !r.value.found) {
                return;
            }
            const auto parsed = nlohmann::json::parse(r.value.entry.value_json, nullptr, false);
            if (!parsed.is_discarded() && parsed.is_array()) {
                std::vector<std::string> pins;
                for (const auto &el : parsed) {
                    if (el.is_string()) {
                        pins.push_back(el.get<std::string>());
                    }
                }
                if (!pins.empty()) {
                    module->catalog_.SetPinnedApps(std::move(pins));
                    module->PublishApps();
                }
            }
        }
    };

    struct ListShellCallback {
        DockModule *module{nullptr};

        void operator()(prism::app::ServiceResult<proto::shell::ListItemsReply> r) const
        {
            if (module && r.Ok()) {
                module->shell_.ResetItems(r.value.items);
                module->PublishShellSlots();
            }
        }
    };

    struct SlotEventCallback {
        DockModule *module{nullptr};

        void operator()(const proto::shell::SlotEvent &ev, int) const
        {
            if (module) {
                module->OnSlotEvent(ev);
            }
        }
    };

    struct SettingsChangedCallback {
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

    struct GetPanelCallback {
        DockModule *module{nullptr};
        std::string item_id;

        void operator()(prism::app::ServiceResult<proto::shell::GetPanelReply> r) const
        {
            if (module && item_id == module->active_panel_item_id_ && r.Ok() && r.value.found) {
                module->PublishPanel(r.value.panel);
            }
        }
    };

    struct NoopAckCallback {
        void operator()(prism::app::ServiceResult<proto::shell::AckReply>) const
        {
        }
    };

    struct NoopSetCallback {
        void operator()(prism::app::ServiceResult<proto::settings::GetReply>) const
        {
        }
    };

    struct NoopShortcutRegCallback {
        void operator()(prism::app::ServiceResult<proto::shortcuts::RegisterReply>) const noexcept
        {
        }
    };

    struct ShortcutTriggeredCallback {
        DockModule *module{nullptr};

        void operator()(const proto::shortcuts::TriggeredEvent &ev, int) const
        {
            if (module) {
                module->OnShortcutTriggered(ev);
            }
        }
    };

    void ConnectServices()
    {
        if (!bus_.Available()) {
            return;
        }

        RefreshInstalledApps();

        proto::settings::Get pins_req;
        pins_req.key = std::string(kPinnedSettingKey);
        pins_call_ = bus_.Send(pins_req, GetPinsCallback{this});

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

    void OnShortcutTriggered(const proto::shortcuts::TriggeredEvent &ev)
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

    void RefreshInstalledApps()
    {
        if (!bus_.Available()) {
            return;
        }
        apps_call_ = bus_.Send(proto::apps::ListInstalled{}, ListAppsCallback{this});
    }

    void PersistPinnedApps()
    {
        if (!bus_.Available()) {
            return;
        }
        proto::settings::Set req;
        req.key = std::string(kPinnedSettingKey);
        req.value_json = nlohmann::json(catalog_.PinnedApps()).dump();
        settings_set_call_ = bus_.Send(req, NoopSetCallback{});
    }

    void LaunchById(std::string_view app_id)
    {
        if (!host_ || !host_->launch_app || app_id.empty()) {
            return;
        }
        const std::uint64_t req_id =
            host_->launch_app(host_->context, {app_id.data(), app_id.size()});
        if (req_id != 0U) {
            catalog_.SetLaunching(app_id, true);
            PublishApps();
        }
    }

    void HandleAiAction(std::string_view action_id)
    {
        if (action_id == "ai_open_settings") {
            LaunchById("demo_settings");
        } else if (action_id == "ai_open_notes") {
            LaunchById("prism_notepad");
        } else if (action_id == "ai_open_music") {
            LaunchById("demo_player");
        } else if (action_id == "ai_toggle_dnd" && bus_.Available()) {
            dnd_enabled_ = !dnd_enabled_;
            proto::settings::Set req;
            req.key = std::string(kDndSettingKey);
            req.value_json = dnd_enabled_ ? "true" : "false";
            settings_set_call_ = bus_.Send(req, NoopSetCallback{});
        }
    }

    void OnSlotEvent(const proto::shell::SlotEvent &ev)
    {
        if (ev.kind == proto::shell::SlotEventKind::PanelUpdated) {
            if (ev.item_id == active_panel_item_id_) {
                RequestPanel(ev.item_id);
            }
            return;
        }

        shell_.ApplySlotEvent(ev);
        PublishShellSlots();

        if (ev.kind == proto::shell::SlotEventKind::Removed &&
            ev.item_id == active_panel_item_id_) {
            active_panel_item_id_.clear();
        }
    }

    void HandlePageMatrix(double delta)
    {
        const auto slice = shell_.BuildMatrixPage(matrix_page_);
        if (slice.page_count <= 1U) {
            matrix_page_ = 0U;
            return;
        }
        if (delta < 0.0) {
            matrix_page_ =
                (slice.page_index == 0U) ? (slice.page_count - 1U) : (slice.page_index - 1U);
        } else {
            matrix_page_ = (slice.page_index + 1U) % slice.page_count;
        }
        PublishShellSlots();
    }

    void HandleOpenRightPanel(std::string_view item_id)
    {
        std::string target_id(item_id);
        if (const auto *item = shell_.FindItem(item_id); item && !item->panel_target_id.empty()) {
            target_id = item->panel_target_id;
        }
        active_panel_item_id_ = target_id;
        if (const auto *item = shell_.FindItem(target_id)) {
            proto::shell::ShellPanel placeholder;
            placeholder.item_id = target_id;
            placeholder.width = item->panel_width > 0U ? item->panel_width : 308U;
            PublishPanel(placeholder);
        }
        InvokeShellAction(target_id, {}, "opened", {});
        RequestPanel(target_id);
    }

    void RequestPanel(std::string_view item_id)
    {
        if (!bus_.Available() || item_id.empty()) {
            return;
        }
        proto::shell::GetPanel req;
        req.item_id.assign(item_id);
        panel_call_ = bus_.Send(req, GetPanelCallback{this, req.item_id});
    }

    void InvokeShellAction(std::string_view item_id, std::string_view control_id,
                           std::string_view action, std::string_view value)
    {
        if (!bus_.Available() || item_id.empty()) {
            return;
        }
        proto::shell::InvokeAction req;
        req.item_id.assign(item_id);
        req.control_id.assign(control_id);
        req.action.assign(action);
        req.value.assign(value);
        action_call_.Release();
        action_call_ = bus_.Send(req, NoopAckCallback{});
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

    void ToggleWorkspaceOverview()
    {
        if (!host_ ||
            host_->struct_size <
                offsetof(PrismHostApiV1, workspace_command) + sizeof(host_->workspace_command) ||
            !host_->workspace_command) {
            return;
        }
        PrismWorkspaceCommandV1 cmd{};
        cmd.struct_size = sizeof(cmd);
        cmd.op = PRISM_WORKSPACE_TOGGLE_OVERVIEW_V1;
        (void)host_->workspace_command(host_->context, &cmd);
    }

    void PublishAll()
    {
        PublishApps();
        PublishCatalog();
        PublishAiLens();
        PublishShellSlots();
        const auto batch = writer_.Batch();
        writer_.SetOverviewActive(overview_active_);
    }

    void PublishApps()
    {
        pinned_owned_.clear();
        for (const auto &info : catalog_.BuildPinnedBar()) {
            pinned_owned_.push_back(MakeOwnedApp(info));
        }
        pinned_buf_.clear();
        pinned_buf_.reserve(pinned_owned_.size());
        for (const auto &entry : pinned_owned_) {
            pinned_buf_.push_back(entry.AsView());
        }

        unpinned_owned_.clear();
        for (const auto &info : catalog_.BuildUnpinnedRunningBar()) {
            unpinned_owned_.push_back(MakeOwnedApp(info));
        }
        unpinned_buf_.clear();
        unpinned_buf_.reserve(unpinned_owned_.size());
        for (const auto &entry : unpinned_owned_) {
            unpinned_buf_.push_back(entry.AsView());
        }

        const auto batch = writer_.Batch();
        writer_.SetPinnedApps(pinned_buf_);
        writer_.SetRunningUnpinnedApps(unpinned_buf_);
        writer_.SetHasUnpinnedRunning(!unpinned_buf_.empty());
    }

    void PublishCatalog()
    {
        catalog_owned_.clear();
        for (const auto &info : catalog_.FilterCatalog(app_search_query_)) {
            catalog_owned_.push_back(MakeOwnedApp(info));
        }
        catalog_buf_.clear();
        catalog_buf_.reserve(catalog_owned_.size());
        for (const auto &entry : catalog_owned_) {
            catalog_buf_.push_back(entry.AsView());
        }

        const std::size_t total = catalog_.VisibleCatalogCount();
        const std::string count_str =
            std::to_string(total) +
            (total == 1U ? " installed application" : " installed applications");

        const auto batch = writer_.Batch();
        writer_.SetAppSearchQuery(app_search_query_);
        writer_.SetCatalogApps(catalog_buf_);
        writer_.SetCatalogCountLabel(count_str);
    }

    void PublishAiLens()
    {
        ai_owned_ = DockShellModel::BuildAiActions(ai_query_);
        ai_buf_.clear();
        ai_buf_.reserve(ai_owned_.size());
        for (const auto &spec : ai_owned_) {
            AiLensAction view{};
            view.action_id = spec.action_id;
            view.icon = spec.icon;
            view.title = spec.title;
            view.subtitle = spec.subtitle;
            view.badge = spec.badge;
            ai_buf_.push_back(view);
        }

        const auto batch = writer_.Batch();
        writer_.SetAiQuery(ai_query_);
        writer_.SetAiActions(ai_buf_);
    }

    void PublishShellSlots()
    {
        left_owned_.clear();
        for (const auto &item : shell_.LeftPluginItems()) {
            left_owned_.push_back(MakeOwnedPlugin(item, false));
        }
        left_buf_.clear();
        for (const auto &entry : left_owned_) {
            left_buf_.push_back(entry.AsView());
        }

        const auto slice = shell_.BuildMatrixPage(matrix_page_);
        matrix_page_ = slice.page_index;

        matrix_row0_owned_.clear();
        for (const auto &m : slice.row0) {
            matrix_row0_owned_.push_back(MakeOwnedMatrixCell(m));
        }
        matrix_row0_buf_.clear();
        matrix_row0_buf_.reserve(matrix_row0_owned_.size());
        for (const auto &entry : matrix_row0_owned_) {
            matrix_row0_buf_.push_back(entry.AsView());
        }

        matrix_row1_owned_.clear();
        for (const auto &m : slice.row1) {
            matrix_row1_owned_.push_back(MakeOwnedMatrixCell(m));
        }
        matrix_row1_buf_.clear();
        matrix_row1_buf_.reserve(matrix_row1_owned_.size());
        for (const auto &entry : matrix_row1_owned_) {
            matrix_row1_buf_.push_back(entry.AsView());
        }

        right_panel_owned_.clear();
        const auto standalones = shell_.RightStandaloneItems();
        for (std::size_t i = 0; i < standalones.size(); ++i) {
            const bool show_div = (i > 0U) || !matrix_row0_buf_.empty();
            right_panel_owned_.push_back(MakeOwnedPlugin(standalones[i], show_div));
        }
        right_panel_buf_.clear();
        for (const auto &entry : right_panel_owned_) {
            right_panel_buf_.push_back(entry.AsView());
        }

        const auto batch = writer_.Batch();
        writer_.SetLeftPluginItems(left_buf_);
        writer_.SetRightPanelItems(right_panel_buf_);
        writer_.SetHasMatrix(!matrix_row0_buf_.empty());
        writer_.SetHasMatrixRow1(!matrix_row1_buf_.empty());
        writer_.SetHasMatrixPages(slice.page_count > 1U);
        writer_.SetHasFoldedAttention(slice.has_folded_attention);
        writer_.SetMatrixRow0(matrix_row0_buf_);
        writer_.SetMatrixRow1(matrix_row1_buf_);
    }

    void PublishPanel(const proto::shell::ShellPanel &panel)
    {
        panel_owned_.clear();
        panel_owned_.reserve(panel.controls.size());
        for (const auto &ctrl : panel.controls) {
            panel_owned_.push_back(MakeOwnedPanelRow(ctrl));
        }
        panel_rows_buf_.clear();
        panel_rows_buf_.reserve(panel_owned_.size());
        for (const auto &row : panel_owned_) {
            panel_rows_buf_.push_back(row.AsView());
        }

        active_header_action_id_ = panel.header_action_id;
        active_footer_action_id_ = panel.footer_action_id;
        const bool has_header_action =
            !panel.header_action_id.empty() && !panel.header_action_label.empty();
        const bool has_header =
            !panel.title.empty() || !panel.subtitle.empty() || has_header_action;
        const bool has_pages = panel.page_count > 1U;
        const bool has_footer_action =
            !panel.footer_action_id.empty() && !panel.footer_action_icon.empty();
        const bool has_footer = has_pages || has_footer_action;
        const double width = static_cast<double>(
            std::clamp<std::uint32_t>(panel.width > 0U ? panel.width : 292U, 180U, 460U));

        page_dots_owned_.clear();
        page_dots_buf_.clear();
        if (has_pages) {
            const std::uint32_t count = std::min<std::uint32_t>(panel.page_count, 6U);
            page_dots_owned_.reserve(count);
            for (std::uint32_t i = 0; i < count; ++i) {
                page_dots_owned_.push_back({std::to_string(i), i == panel.page_index});
            }
            page_dots_buf_.reserve(count);
            for (const auto &dot : page_dots_owned_) {
                page_dots_buf_.push_back(dot.AsView());
            }
        }

        const auto batch = writer_.Batch();
        writer_.SetHasPanelHeader(has_header);
        writer_.SetPanelTitle(panel.title);
        writer_.SetPanelSubtitle(panel.subtitle);
        writer_.SetHasPanelSubtitle(!panel.subtitle.empty());
        writer_.SetPanelWidth(width);
        writer_.SetPanelHeaderActionLabel(panel.header_action_label);
        writer_.SetHasPanelHeaderAction(has_header_action);
        writer_.SetHasPanelFooter(has_footer);
        writer_.SetHasPanelPages(has_pages);
        writer_.SetPanelPageDots(page_dots_buf_);
        writer_.SetHasPanelFooterAction(has_footer_action);
        writer_.SetPanelFooterActionIcon(
            panel.footer_action_icon.empty() ? "settings" : panel.footer_action_icon);
        writer_.SetPanelFooterActionTooltip(
            panel.footer_action_tooltip.empty() ? "Settings" : panel.footer_action_tooltip);
        writer_.SetPanelControls(panel_rows_buf_);
    }

    const PrismHostApiV1 *host_{nullptr};
    Contract::Writer writer_;
    prism::app::MessageBus bus_;
    DockCatalogModel catalog_;
    DockShellModel shell_;

    prism::app::ScopedSubscription slot_sub_;
    prism::app::ScopedSubscription scheme_sub_;
    prism::app::ScopedSubscription shortcut_sub_;
    prism::app::CallGuard apps_call_;
    prism::app::CallGuard pins_call_;
    prism::app::CallGuard shell_list_call_;
    prism::app::CallGuard shortcut_reg_call_;
    prism::app::CallGuard panel_call_;
    prism::app::CallGuard action_call_;
    prism::app::CallGuard settings_set_call_;

    std::string app_search_query_;
    std::string ai_query_;
    std::string active_panel_item_id_;
    std::string active_header_action_id_;
    std::string active_footer_action_id_;
    std::size_t matrix_page_{0};
    bool dnd_enabled_{false};
    bool overview_active_{false};

    std::vector<OwnedAppEntry> pinned_owned_;
    std::vector<DockAppEntry> pinned_buf_;
    std::vector<OwnedAppEntry> unpinned_owned_;
    std::vector<DockAppEntry> unpinned_buf_;
    std::vector<OwnedAppEntry> catalog_owned_;
    std::vector<DockAppEntry> catalog_buf_;
    std::vector<AiActionSpec> ai_owned_;
    std::vector<AiLensAction> ai_buf_;
    std::vector<OwnedPluginItem> left_owned_;
    std::vector<DockPluginItem> left_buf_;
    std::vector<OwnedMatrixCell> matrix_row0_owned_;
    std::vector<DockMatrixCell> matrix_row0_buf_;
    std::vector<OwnedMatrixCell> matrix_row1_owned_;
    std::vector<DockMatrixCell> matrix_row1_buf_;
    std::vector<OwnedPluginItem> right_panel_owned_;
    std::vector<DockPluginItem> right_panel_buf_;
    std::vector<OwnedPanelRow> panel_owned_;
    std::vector<DockPanelRow> panel_rows_buf_;
    std::vector<OwnedPageDot> page_dots_owned_;
    std::vector<PanelPageDot> page_dots_buf_;
};

} // namespace prism::dock

PRISM_REGISTER_MODULE(prism::dock::DockModule, prism::dock::Contract)
