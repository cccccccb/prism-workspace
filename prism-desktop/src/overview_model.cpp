#include "overview_model.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string_view>

namespace prism::desktop {

namespace {

constexpr double kStageBezel = 10.0;
constexpr double kStripHeight = 62.0;
constexpr double kDockReserve = 72.0;
constexpr double kStripDockGap = 14.0;
constexpr double kPeekGap = 28.0;
constexpr double kPeekWidth = 220.0;
constexpr double kCardInnerPadX = 6.0;
constexpr double kCardInnerPadY = 6.0;
constexpr double kCardInnerW = 70.0;
constexpr double kCardInnerH = 36.0;

struct NormalizedBox {
    double nx{0.0};
    double ny{0.0};
    double nw{0.0};
    double nh{0.0};
};

std::vector<NormalizedBox> CollectWorkspaceBoxes(const PrismLayoutStateV1 &state,
                                                 std::uint64_t ws_id, double work_x, double work_y,
                                                 double work_w, double work_h)
{
    std::vector<NormalizedBox> out;
    if (!state.nodes || state.nodes_size == 0U) {
        return out;
    }

    const double safe_w = std::max(1.0, work_w);
    const double safe_h = std::max(1.0, work_h);
    for (std::size_t i = 0; i < state.nodes_size && out.size() < 4U; ++i) {
        const auto &node = state.nodes[i];
        if (node.kind != PRISM_LAYOUT_NODE_VIEW_V1 || node.workspace != ws_id) {
            continue;
        }
        const auto &rect = (node.tile_bounds.width > 1.0 && node.tile_bounds.height > 1.0)
                               ? node.tile_bounds
                               : node.target_bounds;
        if (rect.width <= 1.0 || rect.height <= 1.0) {
            continue;
        }
        const double nx = std::clamp((rect.x - work_x) / safe_w, 0.0, 0.95);
        const double ny = std::clamp((rect.y - work_y) / safe_h, 0.0, 0.95);
        const double nw = std::clamp(rect.width / safe_w, 0.08, 1.0 - nx);
        const double nh = std::clamp(rect.height / safe_h, 0.08, 1.0 - ny);
        out.push_back({nx, ny, nw, nh});
    }
    return out;
}

std::array<MiniTileRect, 4> ProjectBoxes(const std::vector<NormalizedBox> &boxes, double pad_x,
                                         double pad_y, double inner_w, double inner_h,
                                         double inset_gap)
{
    std::array<MiniTileRect, 4> tiles{};
    for (std::size_t i = 0; i < boxes.size() && i < tiles.size(); ++i) {
        const auto &b = boxes[i];
        tiles[i].valid = true;
        tiles[i].x = std::round(pad_x + b.nx * inner_w + inset_gap * 0.5);
        tiles[i].y = std::round(pad_y + b.ny * inner_h + inset_gap * 0.5);
        tiles[i].w = std::max(4.0, std::round(b.nw * inner_w - inset_gap));
        tiles[i].h = std::max(4.0, std::round(b.nh * inner_h - inset_gap));
    }
    return tiles;
}

} // namespace

bool OverviewModel::Update(const PrismLayoutStateV1 &state)
{
    const std::size_t overview_min =
        offsetof(PrismLayoutStateV1, overview_stage_bounds) + sizeof(state.overview_stage_bounds);
    const bool next_active = (state.struct_size >= overview_min) && (state.overview_active != 0U);

    // Zero-allocation fast-path when Overview is inactive: compare active workspace identity
    // directly via string_view without constructing OverviewSnapshotData or normalizing BSP tiles.
    if (!next_active) {
        std::string_view active_sv;
        std::string fallback_name;
        for (std::size_t i = 0; i < state.workspaces_size; ++i) {
            const auto &ws = state.workspaces[i];
            if (ws.active != 0U) {
                if (ws.name && ws.name_size > 0U) {
                    active_sv = std::string_view(ws.name, ws.name_size);
                } else {
                    fallback_name = std::to_string(i + 1U);
                    active_sv = fallback_name;
                }
                break;
            }
        }
        if (active_sv.empty()) {
            active_sv = data_.active_workspace_name;
        }
        if (!data_.active && active_sv == data_.active_workspace_name) {
            return false;
        }

        OverviewSnapshotData next{};
        next.active = false;
        next.active_workspace_name.assign(active_sv);
        next.active_workspace_label = "Workspace " + next.active_workspace_name;
        data_ = std::move(next);
        return true;
    }

    OverviewSnapshotData next{};
    next.active = true;

    double out_w = 1280.0;
    double out_h = 720.0;
    if (state.outputs && state.outputs_size > 0U && state.outputs[0].bounds.width > 1.0 &&
        state.outputs[0].bounds.height > 1.0) {
        out_w = state.outputs[0].bounds.width;
        out_h = state.outputs[0].bounds.height;
    }

    // Standard usable area matching WM WorkArea (Topbar 44px, Dock 72px)
    const double work_x = 0.0;
    const double work_y = 44.0;
    const double work_w = out_w;
    const double work_h = std::max(120.0, out_h - 44.0 - kDockReserve);

    if (state.overview_stage_bounds.width > 1.0 && state.overview_stage_bounds.height > 1.0) {
        next.stage_frame_x = std::round(state.overview_stage_bounds.x - kStageBezel);
        next.stage_frame_y = std::round(state.overview_stage_bounds.y - kStageBezel);
        next.stage_frame_w = std::round(state.overview_stage_bounds.width + 2.0 * kStageBezel);
        next.stage_frame_h = std::round(state.overview_stage_bounds.height + 2.0 * kStageBezel);
    }

    next.stage_pill_y = std::max(48.0, next.stage_frame_y - 11.0);
    const double stage_bottom = next.stage_frame_y + next.stage_frame_h;
    const double ideal_strip_y = out_h - kDockReserve - kStripDockGap - kStripHeight;
    next.strip_y = std::max(stage_bottom + 14.0, ideal_strip_y);

    std::size_t active_idx = 0U;
    bool found_active = false;
    const bool multiple_workspaces = state.workspaces_size > 1U;

    next.workspaces.reserve(state.workspaces_size);
    std::vector<std::vector<NormalizedBox>> all_boxes;
    all_boxes.reserve(state.workspaces_size);

    for (std::size_t i = 0; i < state.workspaces_size; ++i) {
        const auto &ws = state.workspaces[i];
        std::string name = (ws.name && ws.name_size > 0U) ? std::string(ws.name, ws.name_size)
                                                          : std::to_string(i + 1U);
        auto boxes = CollectWorkspaceBoxes(state, ws.id, work_x, work_y, work_w, work_h);
        const bool is_empty = boxes.empty();
        const bool is_active = (ws.active != 0U);

        if (is_active) {
            active_idx = i;
            found_active = true;
            next.active_workspace_name = name;
            next.active_workspace_label = "Workspace " + name;
            next.active_workspace_empty = is_empty;
        }

        OverviewWorkspaceData item{};
        item.name = std::move(name);
        item.active = is_active;
        item.empty = is_empty;
        item.removable = is_empty && multiple_workspaces;
        item.tiles =
            ProjectBoxes(boxes, kCardInnerPadX, kCardInnerPadY, kCardInnerW, kCardInnerH, 2.0);
        next.workspaces.push_back(std::move(item));
        all_boxes.push_back(std::move(boxes));
    }

    if (next.workspaces.empty()) {
        OverviewWorkspaceData fallback{};
        fallback.name = "1";
        fallback.active = true;
        fallback.empty = true;
        next.workspaces.push_back(std::move(fallback));
        all_boxes.emplace_back();
    }

    const double peek_h = std::round(next.stage_frame_h * 0.88);
    const double peek_y = std::round(next.stage_frame_y + (next.stage_frame_h - peek_h) / 2.0);
    const double left_x = std::round(next.stage_frame_x - kPeekGap - kPeekWidth);
    const double right_x = std::round(next.stage_frame_x + next.stage_frame_w + kPeekGap);

    next.right_ghost_x = right_x;
    next.right_ghost_y = peek_y;
    next.right_ghost_w = kPeekWidth;
    next.right_ghost_h = peek_h;

    if (found_active && active_idx > 0U) {
        const std::size_t li = active_idx - 1U;
        next.left_peek.visible = true;
        next.left_peek.name = next.workspaces[li].name;
        next.left_peek.x = left_x;
        next.left_peek.y = peek_y;
        next.left_peek.w = kPeekWidth;
        next.left_peek.h = peek_h;
        next.left_peek.empty = next.workspaces[li].empty;
        next.left_peek.tiles =
            ProjectBoxes(all_boxes[li], 12.0, 12.0, kPeekWidth - 24.0, peek_h - 24.0, 6.0);
    }

    if (found_active && active_idx + 1U < next.workspaces.size()) {
        const std::size_t ri = active_idx + 1U;
        next.right_peek.visible = true;
        next.right_peek.name = next.workspaces[ri].name;
        next.right_peek.x = right_x;
        next.right_peek.y = peek_y;
        next.right_peek.w = kPeekWidth;
        next.right_peek.h = peek_h;
        next.right_peek.empty = next.workspaces[ri].empty;
        next.right_peek.tiles =
            ProjectBoxes(all_boxes[ri], 12.0, 12.0, kPeekWidth - 24.0, peek_h - 24.0, 6.0);
    }

    if (next == data_) {
        return false;
    }
    data_ = std::move(next);
    return true;
}

} // namespace prism::desktop
