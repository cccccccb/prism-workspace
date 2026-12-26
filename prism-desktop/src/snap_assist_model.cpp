#include "snap_assist_model.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string_view>

namespace prism::desktop {

namespace {

constexpr std::size_t kMaxOptionsPerSlot = 8U;

std::string_view BorrowView(const char *data, std::size_t size) noexcept
{
    return (data && size > 0U) ? std::string_view(data, size) : std::string_view{};
}

} // namespace

void SnapAssistModel::SetInstalledApps(std::span<const proto::apps::InstalledApp> apps)
{
    launchable_apps_.clear();
    for (const auto &app : apps) {
        if (app.hidden || app.app_id.empty()) {
            continue;
        }
        LaunchableApp entry;
        entry.app_id = app.app_id;
        entry.name = app.name.empty() ? app.app_id : app.name;
        entry.icon = app.icon.empty() ? std::string("layers") : app.icon;
        launchable_apps_.push_back(std::move(entry));
    }
}

bool SnapAssistModel::RebuildSlots(const prism::app::AppVisualResolver &visuals)
{
    std::vector<OwnedSnapSlot> next;
    if (!overview_active_ && !raw_slots_.empty()) {
        next.reserve(raw_slots_.size());
        for (const auto &raw : raw_slots_) {
            OwnedSnapSlot slot{};
            slot.slot_id = static_cast<double>(raw.slot_id);
            slot.x = std::floor(raw.x);
            slot.y = std::floor(raw.y);
            slot.w = std::max(120.0, std::floor(raw.w));
            slot.h = std::max(96.0, std::floor(raw.h));

            for (const auto &min_view : raw_minimized_) {
                if (slot.owned_options.size() >= kMaxOptionsPerSlot) {
                    break;
                }
                OwnedSnapOption opt{};
                opt.key =
                    "min:" + std::to_string(raw.slot_id) + ":" + std::to_string(min_view.node_id);
                opt.slot_id = slot.slot_id;
                opt.is_minimized = true;
                opt.node_id = static_cast<double>(min_view.node_id);
                opt.app_id = min_view.app_id;
                opt.title = min_view.title.empty() ? min_view.app_id : min_view.title;
                opt.icon = visuals.Resolve(min_view.app_id).icon;
                slot.owned_options.push_back(std::move(opt));
            }

            for (const auto &app : launchable_apps_) {
                if (slot.owned_options.size() >= kMaxOptionsPerSlot) {
                    break;
                }
                OwnedSnapOption opt{};
                opt.key = "app:" + std::to_string(raw.slot_id) + ":" + app.app_id;
                opt.slot_id = slot.slot_id;
                opt.is_minimized = false;
                opt.node_id = 0.0;
                opt.app_id = app.app_id;
                opt.title = app.name;
                opt.icon = app.icon;
                slot.owned_options.push_back(std::move(opt));
            }

            next.push_back(std::move(slot));
        }
    }

    if (next == slots_) {
        return false;
    }
    slots_ = std::move(next);
    return true;
}

bool SnapAssistModel::Update(const PrismLayoutStateV1 &state,
                             const prism::app::AppVisualResolver &visuals)
{
    overview_active_ = (state.overview_active != 0U);
    raw_slots_.clear();
    raw_minimized_.clear();

    if (state.status == 0U && !overview_active_) {
        std::uint64_t active_ws = 0U;
        for (std::size_t i = 0; i < state.workspaces_size; ++i) {
            if (state.workspaces[i].active != 0U) {
                active_ws = state.workspaces[i].id;
                break;
            }
        }

        for (std::size_t i = 0; i < state.nodes_size; ++i) {
            const auto &node = state.nodes[i];
            if (node.workspace != active_ws || node.visible == 0U ||
                node.interactive_placeholder == 0U || node.placeholder_slot_id == 0U ||
                node.tile_bounds.width < 64.0 || node.tile_bounds.height < 64.0) {
                continue;
            }
            raw_slots_.push_back({node.placeholder_slot_id, node.tile_bounds.x, node.tile_bounds.y,
                                  node.tile_bounds.width, node.tile_bounds.height});
        }

        const bool has_min =
            state.struct_size >=
            offsetof(PrismLayoutStateV1, minimized_views_size) + sizeof(state.minimized_views_size);
        if (has_min && state.minimized_views && state.minimized_views_size > 0U) {
            for (std::size_t i = 0; i < state.minimized_views_size; ++i) {
                const auto &mv = state.minimized_views[i];
                if (mv.workspace != active_ws || mv.node_id == 0U) {
                    continue;
                }
                const auto app_sv = BorrowView(mv.app_id, mv.app_id_size);
                const auto title_sv = BorrowView(mv.title, mv.title_size);
                raw_minimized_.push_back(
                    {mv.node_id, std::string(app_sv),
                     title_sv.empty() ? std::string(app_sv) : std::string(title_sv)});
            }
        }
    }

    return RebuildSlots(visuals);
}

bool SnapAssistModel::RefreshInstalledOptions(const prism::app::AppVisualResolver &visuals)
{
    return RebuildSlots(visuals);
}

} // namespace prism::desktop
