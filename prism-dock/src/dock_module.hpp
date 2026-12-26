#pragma once

#include "dock_contract.hpp"
#include "dock_models.hpp"
#include "dock_shortcuts.hpp"
#include "dock_view_buffers.hpp"

#include "prism/app/message_bus.hpp"
#include "prism/protocols/apps.hpp"
#include "prism/protocols/presets.hpp"
#include "prism/protocols/settings.hpp"
#include "prism/protocols/shell.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace prism::dock {

class DockModule {
public:
    explicit DockModule(const PrismHostApiV1 *host);

    void OnTypedAction(std::uint32_t action_id, std::span<const PrismValueV1> args);
    void InstanceEvent(const PrismInstanceEventV1 &event);
    void LaunchEvent(const PrismLaunchEventV1 &event);
    void OnServiceReply(const PrismServiceReplyV1 &reply);
    void OnServiceEvent(const PrismServiceEventV1 &event);
    void LayoutState(const PrismLayoutStateV1 &state);

private:
    struct ListAppsCallback;
    struct ListPresetsCallback;
    struct PresetsEventCallback;
    struct ListShellCallback;
    struct SlotEventCallback;
    struct SettingsChangedCallback;
    struct GetPanelCallback;
    struct NoopAckCallback;
    struct NoopSetCallback;
    struct NoopShortcutRegCallback;
    struct ShortcutTriggeredCallback;

    void ConnectServices();
    void OnShortcutTriggered(const proto::shortcuts::TriggeredEvent &ev);
    void RefreshInstalledApps();
    void RefreshPresets();
    void LaunchById(std::string_view app_id);
    void HandleAiAction(std::string_view action_id);
    void OnSlotEvent(const proto::shell::SlotEvent &ev);
    void HandlePageMatrix(double delta);
    void HandleOpenRightPanel(std::string_view item_id);
    void RequestPanel(std::string_view item_id);
    void InvokeShellAction(std::string_view item_id, std::string_view control_id,
                           std::string_view action, std::string_view value);
    void TogglePopup(std::string_view popup_for);
    void SubmitWorkspaceCommand(const PrismWorkspaceCommandV1 &cmd);
    void ToggleWorkspaceOverview();
    void HandleWindowClick(std::uint64_t node_id);
    void SendApplyPreset(std::string_view preset_id);
    void ReportWindowAnchors();

    void PublishAll();
    void WritePresetsModel();
    void WriteActiveAppsModel();
    void WriteCatalogModel();
    void PublishCatalog();
    void PublishAiLens();
    void WriteAiLens();
    void PublishShellSlots();
    void WriteShellSlots();
    void PublishPanel(const proto::shell::ShellPanel &panel);

    const PrismHostApiV1 *host_{nullptr};
    Contract::Writer writer_;
    prism::app::MessageBus bus_;
    DockCatalogModel catalog_;
    DockWorkspaceTracker workspace_tracker_;
    DockShellModel shell_;

    prism::app::ScopedSubscription presets_sub_;
    prism::app::ScopedSubscription slot_sub_;
    prism::app::ScopedSubscription scheme_sub_;
    prism::app::ScopedSubscription shortcut_sub_;
    prism::app::CallGuard apps_call_;
    prism::app::CallGuard presets_list_call_;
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

    std::vector<OwnedPresetEntry> presets_owned_;
    std::vector<DockPresetEntry> presets_buf_;
    std::vector<OwnedActiveAppEntry> active_apps_owned_;
    std::vector<DockActiveAppEntry> active_apps_buf_;
    std::map<std::uint64_t, PrismLogicalRectV1> reported_anchors_;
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
