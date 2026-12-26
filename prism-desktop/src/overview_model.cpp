#include "overview_model.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <string_view>
#include <unordered_map>

namespace prism::desktop {

namespace {

constexpr double kStageBezel = 10.0;
constexpr double kStripHeight = 50.0;
constexpr double kBandHeight = 134.0;
constexpr double kDockReserve = 72.0;
constexpr double kPeekGap = 28.0;
constexpr double kPeekWidth = 220.0;
constexpr double kCardInnerPadX = 5.0;
constexpr double kCardInnerPadY = 5.0;
constexpr double kCardInnerW = 64.0;
constexpr double kCardInnerH = 30.0;
constexpr std::size_t kMaxCapturedNodes = 23U;
constexpr std::size_t kMaxCapturedDepth = 16U;

struct NormalizedBox {
    double nx{0.0};
    double ny{0.0};
    double nw{0.0};
    double nh{0.0};
    std::string app_id;
};

struct BspDraft {
    bool is_split{false};
    proto::presets::SplitAxis axis{proto::presets::SplitAxis::Horizontal};
    double ratio{0.5};
    std::uint32_t slot_id{0U};
    std::string app_id;
    std::unique_ptr<BspDraft> first;
    std::unique_ptr<BspDraft> second;
};

struct WeightedChild {
    std::unique_ptr<BspDraft> draft;
    double weight{1.0};
};

std::unique_ptr<BspDraft> FoldWeightedChildren(std::vector<WeightedChild> &items,
                                               std::size_t offset, proto::presets::SplitAxis axis)
{
    const std::size_t remaining = items.size() - offset;
    if (remaining == 0U) {
        return nullptr;
    }
    if (remaining == 1U) {
        return std::move(items[offset].draft);
    }

    double total_weight = 0.0;
    for (std::size_t i = offset; i < items.size(); ++i) {
        total_weight += std::max(0.01, items[i].weight);
    }
    const double first_weight = std::max(0.01, items[offset].weight);
    const double ratio = std::clamp(first_weight / std::max(0.01, total_weight), 0.15, 0.85);

    auto split = std::make_unique<BspDraft>();
    split->is_split = true;
    split->axis = axis;
    split->ratio = ratio;
    split->first = std::move(items[offset].draft);
    split->second = FoldWeightedChildren(items, offset + 1U, axis);
    return split;
}

std::unique_ptr<BspDraft>
BuildWorkspaceDraft(std::uint64_t node_id,
                    const std::unordered_map<std::uint64_t, const PrismLayoutNodeV1 *> &nodes,
                    std::uint32_t &next_slot_id, std::size_t depth)
{
    if (depth > kMaxCapturedDepth || next_slot_id > 12U) {
        return nullptr;
    }

    const auto it = nodes.find(node_id);
    if (it == nodes.end() || !it->second) {
        return nullptr;
    }

    const auto &node = *it->second;
    if (node.kind == PRISM_LAYOUT_NODE_VIEW_V1) {
        if (node.placeholder != 0U || node.interactive_placeholder != 0U || !node.app_id ||
            node.app_id_size == 0U) {
            return nullptr;
        }
        auto leaf = std::make_unique<BspDraft>();
        leaf->is_split = false;
        leaf->slot_id = next_slot_id++;
        leaf->app_id.assign(node.app_id, node.app_id_size);
        return leaf;
    }

    if (!node.children || node.children_size == 0U) {
        return nullptr;
    }

    const bool vertical = (node.arrangement == 2U);
    const proto::presets::SplitAxis axis =
        vertical ? proto::presets::SplitAxis::Vertical : proto::presets::SplitAxis::Horizontal;

    std::vector<WeightedChild> children;
    children.reserve(node.children_size);
    for (std::size_t i = 0; i < node.children_size; ++i) {
        const std::uint64_t cid = node.children[i];
        auto child_draft = BuildWorkspaceDraft(cid, nodes, next_slot_id, depth + 1U);
        if (!child_draft) {
            continue;
        }
        double weight = 1.0;
        if (const auto cit = nodes.find(cid); cit != nodes.end() && cit->second) {
            const double frac =
                vertical ? cit->second->height_fraction : cit->second->width_fraction;
            if (std::isfinite(frac) && frac > 0.01) {
                weight = frac;
            }
        }
        children.push_back({std::move(child_draft), weight});
    }

    return FoldWeightedChildren(children, 0U, axis);
}

std::uint32_t FlattenDraft(const BspDraft &draft, std::vector<proto::presets::PresetNode> &out)
{
    const auto idx = static_cast<std::uint32_t>(out.size());
    proto::presets::PresetNode node{};
    node.kind = draft.is_split ? proto::presets::PresetNodeKind::Split
                               : proto::presets::PresetNodeKind::Leaf;
    node.axis = draft.axis;
    node.ratio = draft.ratio;
    node.slot_id = draft.slot_id;
    node.app_id = draft.app_id;
    out.push_back(std::move(node));

    if (draft.is_split) {
        const std::uint32_t first_idx = FlattenDraft(*draft.first, out);
        const std::uint32_t second_idx = FlattenDraft(*draft.second, out);
        out[idx].first_child = first_idx;
        out[idx].second_child = second_idx;
    }
    return idx;
}

std::vector<proto::presets::PresetNode> CaptureWorkspaceNodes(const PrismLayoutStateV1 &state,
                                                              const PrismLayoutWorkspaceV1 &ws)
{
    std::vector<proto::presets::PresetNode> result;
    if (!state.nodes || state.nodes_size == 0U || ws.root == 0U) {
        return result;
    }

    std::unordered_map<std::uint64_t, const PrismLayoutNodeV1 *> node_map;
    for (std::size_t i = 0; i < state.nodes_size; ++i) {
        if (state.nodes[i].workspace == ws.id) {
            node_map.emplace(state.nodes[i].id, &state.nodes[i]);
        }
    }

    std::uint32_t next_slot_id = 1U;
    const auto draft = BuildWorkspaceDraft(ws.root, node_map, next_slot_id, 0U);
    if (!draft) {
        return result;
    }

    (void)FlattenDraft(*draft, result);
    if (result.size() > kMaxCapturedNodes) {
        result.clear();
    }
    return result;
}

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
    for (std::size_t i = 0; i < state.nodes_size && out.size() < 12U; ++i) {
        const auto &node = state.nodes[i];
        if (node.kind != PRISM_LAYOUT_NODE_VIEW_V1 || node.workspace != ws_id ||
            node.interactive_placeholder != 0U) {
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
        std::string app_id;
        if (node.app_id && node.app_id_size > 0U) {
            app_id.assign(node.app_id, node.app_id_size);
        }
        out.push_back({nx, ny, nw, nh, std::move(app_id)});
    }
    return out;
}

std::vector<MiniTileRect> ProjectBoxes(const std::vector<NormalizedBox> &boxes, double pad_x,
                                       double pad_y, double inner_w, double inner_h,
                                       double inset_gap)
{
    std::vector<MiniTileRect> tiles;
    tiles.reserve(boxes.size());
    for (const auto &b : boxes) {
        MiniTileRect tile{};
        tile.x = std::round(pad_x + b.nx * inner_w + inset_gap * 0.5);
        tile.y = std::round(pad_y + b.ny * inner_h + inset_gap * 0.5);
        tile.w = std::max(4.0, std::round(b.nw * inner_w - inset_gap));
        tile.h = std::max(4.0, std::round(b.nh * inner_h - inset_gap));
        tile.app_id = b.app_id;
        tiles.push_back(std::move(tile));
    }
    return tiles;
}

} // namespace

bool OverviewModel::Update(const PrismLayoutStateV1 &state)
{
    const std::size_t overview_min =
        offsetof(PrismLayoutStateV1, overview_stage_bounds) + sizeof(state.overview_stage_bounds);
    const bool next_active = (state.struct_size >= overview_min) && (state.overview_active != 0U);

    if (!next_active) {
        std::string_view active_sv;
        std::string_view active_preset_sv;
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
                if (ws.preset_id && ws.preset_id_size > 0U) {
                    active_preset_sv = std::string_view(ws.preset_id, ws.preset_id_size);
                }
                break;
            }
        }
        if (active_sv.empty()) {
            active_sv = data_.active_workspace_name;
        }
        if (!data_.active && active_sv == data_.active_workspace_name &&
            active_preset_sv == data_.active_workspace_preset_id) {
            return false;
        }

        captured_nodes_.clear();
        OverviewSnapshotData next{};
        next.active = false;
        next.active_workspace_name.assign(active_sv);
        next.active_workspace_preset_id.assign(active_preset_sv);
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

    next.search_y = out_h >= 900.0 ? 58.0 : 48.0;
    next.stage_pill_y = std::max(next.search_y + 40.0, next.stage_frame_y - 12.0);
    const double stage_bottom = next.stage_frame_y + next.stage_frame_h;
    const double max_band_y = out_h - kDockReserve - 8.0 - kBandHeight;
    next.strip_y = std::min(stage_bottom + 12.0, max_band_y - kStripHeight - 10.0);
    next.band_y = std::min(next.strip_y + kStripHeight + 10.0, max_band_y);

    std::size_t active_idx = 0U;
    bool found_active = false;
    const bool multiple_workspaces = state.workspaces_size > 1U;

    next.workspaces.reserve(state.workspaces_size);
    std::vector<std::vector<NormalizedBox>> all_boxes;
    all_boxes.reserve(state.workspaces_size);
    std::unordered_map<std::string, std::vector<proto::presets::PresetNode>> next_captured;

    for (std::size_t i = 0; i < state.workspaces_size; ++i) {
        const auto &ws = state.workspaces[i];
        std::string name = (ws.name && ws.name_size > 0U) ? std::string(ws.name, ws.name_size)
                                                          : std::to_string(i + 1U);
        std::string preset_id = (ws.preset_id && ws.preset_id_size > 0U)
                                    ? std::string(ws.preset_id, ws.preset_id_size)
                                    : std::string{};
        auto boxes = CollectWorkspaceBoxes(state, ws.id, work_x, work_y, work_w, work_h);
        auto captured = CaptureWorkspaceNodes(state, ws);

        // Workspaces holding minimized windows remain non-empty and show dimmed placeholder tiles.
        std::vector<std::string> minimized_apps;
        const bool has_min =
            state.struct_size >=
            offsetof(PrismLayoutStateV1, minimized_views_size) + sizeof(state.minimized_views_size);
        if (has_min && state.minimized_views && state.minimized_views_size > 0U) {
            for (std::size_t m = 0; m < state.minimized_views_size && minimized_apps.size() < 4U;
                 ++m) {
                if (state.minimized_views[m].workspace == ws.id) {
                    const auto &mv = state.minimized_views[m];
                    minimized_apps.emplace_back(mv.app_id && mv.app_id_size > 0U
                                                    ? std::string(mv.app_id, mv.app_id_size)
                                                    : std::string{});
                }
            }
        }
        if (boxes.empty() && !minimized_apps.empty()) {
            const double slice_w = 1.0 / static_cast<double>(minimized_apps.size());
            for (std::size_t m = 0; m < minimized_apps.size(); ++m) {
                boxes.push_back(
                    {slice_w * static_cast<double>(m), 0.12, slice_w, 0.76, minimized_apps[m]});
            }
        }

        const bool is_empty = boxes.empty() && minimized_apps.empty();
        const bool is_active = (ws.active != 0U);
        const bool can_save = !captured.empty() && preset_id.empty();

        if (!captured.empty()) {
            next_captured.emplace(name, std::move(captured));
        }

        if (is_active) {
            active_idx = i;
            found_active = true;
            next.active_workspace_name = name;
            next.active_workspace_preset_id = preset_id;
            next.active_workspace_empty = is_empty;
            next.active_workspace_can_save = can_save;
        }

        OverviewWorkspaceData item{};
        item.name = std::move(name);
        item.preset_id = std::move(preset_id);
        item.active = is_active;
        item.empty = is_empty;
        item.removable = is_empty && multiple_workspaces;
        item.can_save = can_save;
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

    captured_nodes_ = std::move(next_captured);
    if (next == data_) {
        return false;
    }
    data_ = std::move(next);
    return true;
}

std::vector<proto::presets::PresetNode>
OverviewModel::CapturedNodesForWorkspace(std::string_view workspace_name) const
{
    const auto it = captured_nodes_.find(std::string(workspace_name));
    if (it == captured_nodes_.end()) {
        return {};
    }
    return it->second;
}

} // namespace prism::desktop
