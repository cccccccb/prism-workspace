#include "dock_models.hpp"

#include "prism/app/app_visuals.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <utility>

namespace prism::dock {

namespace {

std::string ToLower(std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    for (unsigned char ch : s) {
        out.push_back(static_cast<char>(std::tolower(ch)));
    }
    return out;
}

bool ContainsCaseInsensitive(std::string_view haystack, std::string_view needle)
{
    if (needle.empty()) {
        return true;
    }
    return ToLower(haystack).find(ToLower(needle)) != std::string::npos;
}

void SortShellItems(std::vector<proto::shell::ShellItem> &items)
{
    std::sort(items.begin(), items.end(),
              [](const proto::shell::ShellItem &a, const proto::shell::ShellItem &b) {
                  if (a.order != b.order) {
                      return a.order < b.order;
                  }
                  return a.item_id < b.item_id;
              });
}

bool CompareActiveWindowsByNodeId(const ActiveWindowInfo &a, const ActiveWindowInfo &b) noexcept
{
    return a.node_id < b.node_id;
}

bool SameLogicalRect(const PrismLogicalRectV1 &a, const PrismLogicalRectV1 &b) noexcept
{
    return std::abs(a.x - b.x) < 0.5 && std::abs(a.y - b.y) < 0.5 &&
           std::abs(a.width - b.width) < 0.5 && std::abs(a.height - b.height) < 0.5;
}

} // namespace

std::vector<PrismLogicalRectV1> ComputeDockAppAnchors(const DockAnchorLayoutMetrics &m)
{
    std::vector<PrismLogicalRectV1> rects;
    if (m.active_app_count == 0U || m.output_bounds.width <= 1.0 || m.output_bounds.height <= 1.0) {
        return rects;
    }

    constexpr double kDockHeight = 48.0;
    constexpr double kDockBottomInset = 12.0;
    constexpr double kGroupSpacing = 8.0;
    constexpr double kIconSize = 34.0;
    constexpr double kIconSpacing = 8.0;
    constexpr double kAppsPadX = 10.0;

    // Left capsule: Apps(30) + Workspaces(30) + N_left*(30) + separator(1) + AI pill(~44)
    const double left_items = 2.0 + static_cast<double>(m.left_plugin_count);
    const double left_w = 18.0 + (left_items * 30.0) + (left_items * 6.0) + 1.0 + 6.0 + 44.0;

    const double presets_w = m.preset_strip_count > 0U
                                 ? (18.0 + static_cast<double>(m.preset_strip_count) * 48.0 +
                                    static_cast<double>(m.preset_strip_count - 1U) * 7.0)
                                 : 0.0;

    const double apps_w = (2.0 * kAppsPadX) + static_cast<double>(m.active_app_count) * kIconSize +
                          static_cast<double>(m.active_app_count - 1U) * kIconSpacing;

    double right_inner = 0.0;
    if (m.matrix_cols > 0U) {
        right_inner += static_cast<double>(m.matrix_cols) * 22.0 +
                       static_cast<double>(m.matrix_cols - 1U) * 4.0;
        if (m.has_matrix_pages) {
            right_inner += 4.0 + 16.0;
        }
    }
    if (m.right_standalone_count > 0U) {
        if (right_inner > 0.0) {
            right_inner += 7.0;
        }
        right_inner += static_cast<double>(m.right_standalone_count) * 30.0 +
                       static_cast<double>(m.right_standalone_count - 1U) * 6.0;
    }
    const double right_w = right_inner > 0.0 ? (16.0 + right_inner) : 46.0;

    double total_w = left_w + kGroupSpacing + apps_w + kGroupSpacing + right_w;
    if (presets_w > 0.0) {
        total_w += kGroupSpacing + presets_w;
    }

    const double start_x = m.output_bounds.x + std::floor((m.output_bounds.width - total_w) * 0.5);
    double apps_capsule_x = start_x + left_w + kGroupSpacing;
    if (presets_w > 0.0) {
        apps_capsule_x += presets_w + kGroupSpacing;
    }
    const double icon_y =
        m.output_bounds.y + m.output_bounds.height - kDockBottomInset - kDockHeight + 4.0;

    rects.reserve(m.active_app_count);
    for (std::size_t i = 0; i < m.active_app_count; ++i) {
        const double ix =
            apps_capsule_x + kAppsPadX + static_cast<double>(i) * (kIconSize + kIconSpacing);
        rects.push_back({std::floor(ix), std::floor(icon_y), kIconSize, kIconSize});
    }
    return rects;
}

std::uint8_t DockCatalogModel::AccentKindFor(std::string_view accent) noexcept
{
    return prism::app::ResolveAppAccentKind(accent);
}

void DockCatalogModel::SetInstalledApps(const std::vector<proto::apps::InstalledApp> &apps)
{
    installed_.clear();
    for (const auto &app : apps) {
        if (!app.app_id.empty()) {
            installed_.insert_or_assign(app.app_id, app);
        }
    }
}

void DockCatalogModel::ClearRunningInstances()
{
    running_instances_.clear();
}

void DockCatalogModel::UpsertRunningInstance(std::uint64_t instance_id, std::string app_id)
{
    if (!app_id.empty()) {
        running_instances_[instance_id] = std::move(app_id);
    }
}

void DockCatalogModel::RemoveRunningInstance(std::uint64_t instance_id)
{
    running_instances_.erase(instance_id);
}

void DockCatalogModel::SetLaunching(std::string_view app_id, bool launching)
{
    if (launching) {
        launching_[std::string(app_id)] = true;
    } else {
        launching_.erase(std::string(app_id));
    }
}

bool DockCatalogModel::IsRunning(std::string_view app_id) const
{
    for (const auto &[id, running_app] : running_instances_) {
        (void)id;
        if (running_app == app_id) {
            return true;
        }
    }
    return false;
}

ResolvedAppInfo DockCatalogModel::ResolveOne(std::string_view app_id) const
{
    ResolvedAppInfo out;
    out.app_id = std::string(app_id);
    out.name = std::string(app_id);
    out.icon = "layers";
    out.running = IsRunning(app_id);
    if (const auto lit = launching_.find(out.app_id); lit != launching_.end()) {
        out.launching = lit->second;
    }

    if (const auto it = installed_.find(out.app_id); it != installed_.end()) {
        if (!it->second.name.empty()) {
            out.name = it->second.name;
        }
        if (!it->second.icon.empty()) {
            out.icon = it->second.icon;
        }
        out.accent_kind = AccentKindFor(it->second.accent);
    }
    return out;
}

std::vector<ResolvedAppInfo> DockCatalogModel::BuildCatalogEntries() const
{
    std::vector<ResolvedAppInfo> out;
    out.reserve(installed_.size());
    for (const auto &[app_id, app] : installed_) {
        if (app.hidden) {
            continue;
        }
        out.push_back(ResolveOne(app_id));
    }
    std::sort(out.begin(), out.end(), [](const ResolvedAppInfo &a, const ResolvedAppInfo &b) {
        return a.name != b.name ? a.name < b.name : a.app_id < b.app_id;
    });
    return out;
}

LayoutSyncDelta DockWorkspaceTracker::UpdateLayout(const PrismLayoutStateV1 &state)
{
    LayoutSyncDelta delta{};
    const std::size_t min_size =
        offsetof(PrismLayoutStateV1, overview_active) + sizeof(state.overview_active);
    if (state.struct_size < min_size) {
        return delta;
    }

    const bool next_overview = (state.overview_active != 0U);
    if (next_overview != overview_active_) {
        overview_active_ = next_overview;
        delta.overview_changed = true;
    }

    for (std::size_t i = 0; i < state.outputs_size; ++i) {
        const auto &out = state.outputs[i];
        if ((out.primary != 0U || i == 0U) && out.bounds.width > 1.0 && out.bounds.height > 1.0) {
            if (!SameLogicalRect(output_bounds_, out.bounds)) {
                output_bounds_ = out.bounds;
                delta.output_changed = true;
            }
            if (out.primary != 0U) {
                break;
            }
        }
    }

    std::uint64_t active_ws_id = 0U;
    std::string next_active_preset_id;
    std::unordered_set<std::string> next_open_presets;
    for (std::size_t i = 0; i < state.workspaces_size; ++i) {
        const auto &ws = state.workspaces[i];
        std::string pid;
        if (ws.preset_id && ws.preset_id_size > 0U) {
            pid.assign(ws.preset_id, ws.preset_id_size);
            next_open_presets.insert(pid);
        }
        if (ws.active != 0U) {
            active_ws_id = ws.id;
            next_active_preset_id = std::move(pid);
        }
    }

    if (next_active_preset_id != active_preset_id_ || next_open_presets != open_preset_ids_) {
        active_preset_id_ = std::move(next_active_preset_id);
        open_preset_ids_ = std::move(next_open_presets);
        delta.presets_changed = true;
    }

    std::vector<ActiveWindowInfo> next_windows;
    if (active_ws_id != 0U && state.nodes) {
        for (std::size_t i = 0; i < state.nodes_size; ++i) {
            const auto &node = state.nodes[i];
            if (node.kind != PRISM_LAYOUT_NODE_VIEW_V1 || node.workspace != active_ws_id ||
                node.placeholder != 0U || node.interactive_placeholder != 0U || !node.app_id ||
                node.app_id_size == 0U) {
                continue;
            }
            ActiveWindowInfo win{};
            win.node_id = node.id;
            win.app_id.assign(node.app_id, node.app_id_size);
            if (node.title && node.title_size > 0U) {
                win.title.assign(node.title, node.title_size);
            }
            win.focused = (node.focused != 0U);
            win.minimized = false;
            next_windows.push_back(std::move(win));
        }
    }

    const bool has_minimized =
        state.struct_size >=
        offsetof(PrismLayoutStateV1, minimized_views_size) + sizeof(state.minimized_views_size);
    if (active_ws_id != 0U && has_minimized && state.minimized_views &&
        state.minimized_views_size > 0U) {
        for (std::size_t i = 0; i < state.minimized_views_size; ++i) {
            const auto &mv = state.minimized_views[i];
            if (mv.workspace != active_ws_id || mv.node_id == 0U || !mv.app_id ||
                mv.app_id_size == 0U) {
                continue;
            }
            ActiveWindowInfo win{};
            win.node_id = mv.node_id;
            win.app_id.assign(mv.app_id, mv.app_id_size);
            if (mv.title && mv.title_size > 0U) {
                win.title.assign(mv.title, mv.title_size);
            }
            win.focused = false;
            win.minimized = true;
            next_windows.push_back(std::move(win));
        }
    }

    std::sort(next_windows.begin(), next_windows.end(), CompareActiveWindowsByNodeId);

    if (next_windows != active_windows_) {
        active_windows_ = std::move(next_windows);
        delta.active_apps_changed = true;
    }
    return delta;
}

const ActiveWindowInfo *DockWorkspaceTracker::FindWindow(std::uint64_t node_id) const noexcept
{
    for (const auto &win : active_windows_) {
        if (win.node_id == node_id) {
            return &win;
        }
    }
    return nullptr;
}

std::size_t DockWorkspaceTracker::DockStripPresetCount() const noexcept
{
    std::size_t total = 0U;
    for (const auto &preset : presets_) {
        if (preset.pinned || preset.ai_recommended) {
            ++total;
        }
    }
    return total;
}

void DockWorkspaceTracker::SetPresets(std::vector<proto::presets::WorkspacePreset> presets)
{
    presets_ = std::move(presets);
}

void DockShellModel::ResetItems(const std::vector<proto::shell::ShellItem> &items)
{
    items_.clear();
    for (const auto &item : items) {
        items_.insert_or_assign(item.item_id, item);
    }
}

bool DockShellModel::ApplySlotEvent(const proto::shell::SlotEvent &event)
{
    if (event.kind == proto::shell::SlotEventKind::Removed) {
        return items_.erase(event.item_id) > 0U;
    }
    if (event.kind == proto::shell::SlotEventKind::Upserted) {
        items_.insert_or_assign(event.item_id, event.item);
        return true;
    }
    return false;
}

std::vector<proto::shell::ShellItem> DockShellModel::LeftPluginItems() const
{
    std::vector<proto::shell::ShellItem> out;
    for (const auto &[id, item] : items_) {
        (void)id;
        if (item.slot == proto::shell::Slot::DockLeft && item.visible) {
            out.push_back(item);
        }
    }
    SortShellItems(out);
    return out;
}

std::vector<proto::shell::ShellItem> DockShellModel::RightMatrixItems() const
{
    std::vector<proto::shell::ShellItem> out;
    for (const auto &[id, item] : items_) {
        (void)id;
        if (item.slot == proto::shell::Slot::DockRight && item.visible && !item.standalone) {
            out.push_back(item);
        }
    }
    SortShellItems(out);
    return out;
}

MatrixPageSlice DockShellModel::BuildMatrixPage(std::size_t requested_page) const
{
    MatrixPageSlice slice;
    const auto all = RightMatrixItems();
    if (all.empty()) {
        return slice;
    }

    slice.page_count = (all.size() + kMatrixPageSize - 1U) / kMatrixPageSize;
    slice.page_index = std::min(requested_page, slice.page_count - 1U);

    const std::size_t begin = slice.page_index * kMatrixPageSize;
    const std::size_t end = std::min(all.size(), begin + kMatrixPageSize);
    const std::size_t page_len = end - begin;
    const std::size_t cols =
        std::min<std::size_t>(4U, std::max<std::size_t>(1U, (page_len + 1U) / 2U));

    for (std::size_t i = 0; i < page_len; ++i) {
        if (i < cols) {
            slice.row0.push_back(all[begin + i]);
        } else {
            slice.row1.push_back(all[begin + i]);
        }
    }

    for (std::size_t i = 0; i < all.size(); ++i) {
        const std::size_t p = i / kMatrixPageSize;
        if (p == slice.page_index) {
            continue;
        }
        if (all[i].attention || all[i].badge_count > 0U) {
            slice.has_folded_attention = true;
            slice.attention_page = p;
            break;
        }
    }
    return slice;
}

std::vector<proto::shell::ShellItem> DockShellModel::RightStandaloneItems() const
{
    std::vector<proto::shell::ShellItem> out;
    for (const auto &[id, item] : items_) {
        (void)id;
        if (item.slot == proto::shell::Slot::DockRight && item.visible && item.standalone) {
            out.push_back(item);
        }
    }
    SortShellItems(out);
    return out;
}

const proto::shell::ShellItem *DockShellModel::FindItem(std::string_view item_id) const noexcept
{
    const auto it = items_.find(std::string(item_id));
    return it == items_.end() ? nullptr : &it->second;
}

std::vector<AiActionSpec> DockShellModel::BuildAiActions(std::string_view query)
{
    const std::vector<AiActionSpec> all = {
        {"ai_open_settings", "settings", "Telemetry", "", ""},
        {"ai_open_notes", "document", "Notes", "", ""},
        {"ai_open_music", "music", "Music", "", ""},
        {"ai_toggle_dnd", "moon", "Focus", "", ""},
    };

    std::vector<AiActionSpec> out;
    for (const auto &item : all) {
        if (ContainsCaseInsensitive(item.title, query)) {
            out.push_back(item);
        }
    }
    return out;
}

} // namespace prism::dock
