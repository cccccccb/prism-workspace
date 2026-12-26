#pragma once

#include "prism/contracts/app_control.h"
#include "prism/protocols/apps.hpp"
#include "prism/protocols/presets.hpp"
#include "prism/protocols/shell.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace prism::dock {

struct ResolvedAppInfo {
    std::string app_id;
    std::string name;
    std::string icon;
    std::uint8_t accent_kind{0};
    bool running{false};
    bool pinned{false};
    bool launching{false};
};

struct ActiveWindowInfo {
    std::uint64_t node_id{0};
    std::string app_id;
    std::string title;
    bool focused{false};
    bool minimized{false};

    bool operator==(const ActiveWindowInfo &) const noexcept = default;
};

struct LayoutSyncDelta {
    bool overview_changed{false};
    bool presets_changed{false};
    bool active_apps_changed{false};
    bool output_changed{false};
};

struct DockAnchorLayoutMetrics {
    PrismLogicalRectV1 output_bounds{0.0, 0.0, 1920.0, 1080.0};
    std::size_t left_plugin_count{0U};
    std::size_t preset_strip_count{0U};
    std::size_t active_app_count{0U};
    std::size_t matrix_cols{0U};
    bool has_matrix_pages{false};
    std::size_t right_standalone_count{0U};
};

std::vector<PrismLogicalRectV1> ComputeDockAppAnchors(const DockAnchorLayoutMetrics &metrics);

struct AiActionSpec {
    std::string action_id;
    std::string icon;
    std::string title;
    std::string subtitle;
    std::string badge;
};

class DockCatalogModel {
public:
    void SetInstalledApps(const std::vector<proto::apps::InstalledApp> &apps);
    void ClearRunningInstances();
    void UpsertRunningInstance(std::uint64_t instance_id, std::string app_id);
    void RemoveRunningInstance(std::uint64_t instance_id);
    void SetLaunching(std::string_view app_id, bool launching);

    ResolvedAppInfo ResolveOne(std::string_view app_id) const;
    std::vector<ResolvedAppInfo> BuildCatalogEntries() const;

    static std::uint8_t AccentKindFor(std::string_view accent) noexcept;

private:
    bool IsRunning(std::string_view app_id) const;

    std::unordered_map<std::string, proto::apps::InstalledApp> installed_;
    std::map<std::uint64_t, std::string> running_instances_;
    std::unordered_map<std::string, bool> launching_;
};

class DockWorkspaceTracker {
public:
    LayoutSyncDelta UpdateLayout(const PrismLayoutStateV1 &state);
    void SetPresets(std::vector<proto::presets::WorkspacePreset> presets);

    bool OverviewActive() const noexcept
    {
        return overview_active_;
    }

    const std::vector<ActiveWindowInfo> &ActiveWindows() const noexcept
    {
        return active_windows_;
    }

    const std::vector<proto::presets::WorkspacePreset> &Presets() const noexcept
    {
        return presets_;
    }

    bool IsPresetOpen(const std::string &preset_id) const noexcept
    {
        return open_preset_ids_.contains(preset_id);
    }

    bool IsPresetActive(const std::string &preset_id) const noexcept
    {
        return !active_preset_id_.empty() && active_preset_id_ == preset_id;
    }

    const PrismLogicalRectV1 &OutputBounds() const noexcept
    {
        return output_bounds_;
    }

    const ActiveWindowInfo *FindWindow(std::uint64_t node_id) const noexcept;
    std::size_t DockStripPresetCount() const noexcept;

private:
    bool overview_active_{false};
    PrismLogicalRectV1 output_bounds_{0.0, 0.0, 1920.0, 1080.0};
    std::string active_preset_id_;
    std::unordered_set<std::string> open_preset_ids_;
    std::vector<ActiveWindowInfo> active_windows_;
    std::vector<proto::presets::WorkspacePreset> presets_;
};

struct MatrixPageSlice {
    std::vector<proto::shell::ShellItem> row0;
    std::vector<proto::shell::ShellItem> row1;
    std::size_t page_index{0};
    std::size_t page_count{1};
    bool has_folded_attention{false};
    std::size_t attention_page{0};
};

class DockShellModel {
public:
    static constexpr std::size_t kMatrixPageSize = 8U;
    static constexpr std::uint32_t kDockSlotMask =
        (1U << static_cast<std::uint32_t>(proto::shell::Slot::DockLeft)) |
        (1U << static_cast<std::uint32_t>(proto::shell::Slot::DockRight));

    void ResetItems(const std::vector<proto::shell::ShellItem> &items);
    bool ApplySlotEvent(const proto::shell::SlotEvent &event);

    std::vector<proto::shell::ShellItem> LeftPluginItems() const;
    std::vector<proto::shell::ShellItem> RightMatrixItems() const;
    MatrixPageSlice BuildMatrixPage(std::size_t requested_page) const;
    std::vector<proto::shell::ShellItem> RightStandaloneItems() const;
    const proto::shell::ShellItem *FindItem(std::string_view item_id) const noexcept;

    static std::vector<AiActionSpec> BuildAiActions(std::string_view query);

private:
    std::unordered_map<std::string, proto::shell::ShellItem> items_;
};

} // namespace prism::dock
