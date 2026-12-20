#include "blueprint_model.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace prism::topbar {

namespace {

constexpr double kCanvasPad = 6.0;
constexpr double kTileGapShrink = 3.5;
constexpr double kMinTileExtent = 20.0;
constexpr double kSeamBadgeSize = 22.0;
constexpr double kDropEdgeFraction = 0.27;
constexpr double kSnapThreshold = 0.035;
constexpr std::size_t kMinWorkspaceTabs = 3U;

constexpr std::array<double, 3> kMagneticRatios = {1.0 / 3.0, 0.5, 2.0 / 3.0};

struct AppIconEntry {
    std::string_view app_id;
    std::string_view icon;
    std::string_view display;
};

constexpr std::array<AppIconEntry, 6> kKnownApps = {{
    {"prism_notepad", "document", "Notepad"},
    {"demo_player", "music", "Music"},
    {"demo_settings", "settings", "Settings"},
    {"prism_files", "folder", "Files"},
    {"prism_terminal", "activity", "Terminal"},
    {"prism_monitor", "cpu", "Monitor"},
}};

struct CanvasTransform {
    double src_x{0.0};
    double src_y{0.0};
    double scale{1.0};
    double dst_x{kCanvasPad};
    double dst_y{kCanvasPad};
};

CanvasTransform ComputeCanvasTransform(const PrismLogicalRectV1 &area) noexcept
{
    const double inner_w = BlueprintModel::kCanvasWidth - 2.0 * kCanvasPad;
    const double inner_h = BlueprintModel::kCanvasHeight - 2.0 * kCanvasPad;
    const double safe_w = std::max(1.0, area.width);
    const double safe_h = std::max(1.0, area.height);
    const double scale = std::min(inner_w / safe_w, inner_h / safe_h);
    const double proj_w = safe_w * scale;
    const double proj_h = safe_h * scale;
    return {area.x, area.y, scale, kCanvasPad + (inner_w - proj_w) * 0.5,
            kCanvasPad + (inner_h - proj_h) * 0.5};
}

double ProjectX(const CanvasTransform &tx, double x) noexcept
{
    return tx.dst_x + (x - tx.src_x) * tx.scale;
}

double ProjectY(const CanvasTransform &tx, double y) noexcept
{
    return tx.dst_y + (y - tx.src_y) * tx.scale;
}

PrismLogicalRectV1 ComputeActiveWorkArea(const PrismLayoutStateV1 &state,
                                         const PrismLayoutWorkspaceV1 *active) noexcept
{
    if (active) {
        for (std::size_t i = 0; i < state.nodes_size; ++i) {
            const auto &node = state.nodes[i];
            if (node.id == active->root && node.tile_bounds.width > 1.0 &&
                node.tile_bounds.height > 1.0) {
                return node.tile_bounds;
            }
        }
    }

    double min_x = std::numeric_limits<double>::max();
    double min_y = std::numeric_limits<double>::max();
    double max_x = std::numeric_limits<double>::lowest();
    double max_y = std::numeric_limits<double>::lowest();
    bool found = false;

    for (std::size_t i = 0; i < state.nodes_size; ++i) {
        const auto &node = state.nodes[i];
        if (!active || node.workspace != active->id || node.kind != 1 || !node.visible) {
            continue;
        }
        min_x = std::min(min_x, node.tile_bounds.x);
        min_y = std::min(min_y, node.tile_bounds.y);
        max_x = std::max(max_x, node.tile_bounds.x + node.tile_bounds.width);
        max_y = std::max(max_y, node.tile_bounds.y + node.tile_bounds.height);
        found = true;
    }

    if (found && max_x > min_x && max_y > min_y) {
        return {min_x, min_y, max_x - min_x, max_y - min_y};
    }

    if (active) {
        for (std::size_t i = 0; i < state.outputs_size; ++i) {
            if (state.outputs[i].id == active->output && state.outputs[i].bounds.width > 1.0 &&
                state.outputs[i].bounds.height > 1.0) {
                return state.outputs[i].bounds;
            }
        }
    }

    return {0.0, 0.0, 1280.0, 720.0};
}

bool HasWorkspaceName(const std::vector<WorkspaceEntry> &entries, std::string_view name) noexcept
{
    for (const auto &entry : entries) {
        if (entry.name == name) {
            return true;
        }
    }
    return false;
}

bool WorkspaceNameLess(const WorkspaceEntry &a, const WorkspaceEntry &b) noexcept
{
    int na = 0;
    int nb = 0;
    const auto ra = std::from_chars(a.name.data(), a.name.data() + a.name.size(), na);
    const auto rb = std::from_chars(b.name.data(), b.name.data() + b.name.size(), nb);
    if (ra.ec == std::errc{} && rb.ec == std::errc{}) {
        return na < nb;
    }
    return a.name < b.name;
}

} // namespace

std::string_view BlueprintModel::IconForAppId(std::string_view app_id) noexcept
{
    for (const auto &entry : kKnownApps) {
        if (entry.app_id == app_id) {
            return entry.icon;
        }
    }
    return "monitor";
}

std::string BlueprintModel::ShortTileLabel(std::string_view app_id, std::string_view title)
{
    for (const auto &entry : kKnownApps) {
        if (entry.app_id == app_id) {
            return std::string(entry.display);
        }
    }

    const std::string_view source = !title.empty() ? title : app_id;
    if (source.empty()) {
        return "Window";
    }

    constexpr std::size_t kMaxChars = 14;
    if (source.size() <= kMaxChars) {
        return std::string(source);
    }

    return std::string(source.substr(0, kMaxChars));
}

void BlueprintModel::Rebuild(const PrismLayoutStateV1 &state)
{
    tiles_.clear();
    seams_.clear();
    workspaces_.clear();

    const PrismLayoutWorkspaceV1 *active = nullptr;
    workspaces_.reserve(std::max<std::size_t>(state.workspaces_size, kMinWorkspaceTabs));
    for (std::size_t i = 0; i < state.workspaces_size; ++i) {
        const auto &ws = state.workspaces[i];
        std::string ws_name(ws.name ? ws.name : "", ws.name ? ws.name_size : 0);
        if (ws_name.empty()) {
            ws_name = std::to_string(i + 1);
        }
        workspaces_.push_back({ws.id, ws_name, ws.active != 0});
        if (ws.active != 0) {
            active = &ws;
            active_workspace_name_ = ws_name;
            active_preset_ = WmBridge::PresetFromCode(ws.preset);
        }
    }

    // Ensure spaces 1..3 are always one click away in the segmented bar (matches V4 spec).
    std::uint64_t synthetic_id = 1000000ULL;
    for (std::size_t slot = 1; slot <= kMinWorkspaceTabs; ++slot) {
        const std::string slot_name = std::to_string(slot);
        if (!HasWorkspaceName(workspaces_, slot_name)) {
            workspaces_.push_back({synthetic_id++, slot_name, false});
        }
    }
    std::sort(workspaces_.begin(), workspaces_.end(), WorkspaceNameLess);

    if (!active) {
        summary_text_ = "Space 1";
        return;
    }

    const PrismLogicalRectV1 area = ComputeActiveWorkArea(state, active);
    const CanvasTransform tx = ComputeCanvasTransform(area);
    const std::uint64_t ai_target =
        state.struct_size >=
                offsetof(PrismLayoutStateV1, ai_target_node_id) + sizeof(state.ai_target_node_id)
            ? state.ai_target_node_id
            : 0;

    node_bounds_.clear();
    node_bounds_.reserve(state.nodes_size);

    for (std::size_t i = 0; i < state.nodes_size; ++i) {
        const auto &node = state.nodes[i];
        if (node.workspace != active->id) {
            continue;
        }
        node_bounds_.emplace(node.id, node.tile_bounds);
        if (node.kind != 1 || !node.visible) {
            continue;
        }

        const double x0 = ProjectX(tx, node.tile_bounds.x) + kTileGapShrink;
        const double y0 = ProjectY(tx, node.tile_bounds.y) + kTileGapShrink;
        const double w =
            std::max(kMinTileExtent, node.tile_bounds.width * tx.scale - 2.0 * kTileGapShrink);
        const double h =
            std::max(kMinTileExtent, node.tile_bounds.height * tx.scale - 2.0 * kTileGapShrink);

        const std::string_view app_id(node.app_id ? node.app_id : "",
                                      node.app_id ? node.app_id_size : 0);
        const std::string_view title(node.title ? node.title : "",
                                     node.title ? node.title_size : 0);

        ProjectedTile tile;
        tile.node_id = node.id;
        tile.pos_x = std::clamp(std::round(x0), 0.0, std::max(0.0, kCanvasWidth - w));
        tile.pos_y = std::clamp(std::round(y0), 0.0, std::max(0.0, kCanvasHeight - h));
        tile.tile_w = std::round(std::min(w, kCanvasWidth - tile.pos_x));
        tile.tile_h = std::round(std::min(h, kCanvasHeight - tile.pos_y));
        tile.label = ShortTileLabel(app_id, title);
        tile.icon_name = std::string(IconForAppId(app_id));
        tile.focused = node.focused != 0;
        tile.ai_targeted = (ai_target != 0 && node.id == ai_target);
        tiles_.push_back(std::move(tile));
    }

    for (std::size_t i = 0; i < state.boundaries_size; ++i) {
        const auto &b = state.boundaries[i];
        if (b.workspace != active->id || !b.visible) {
            continue;
        }

        const bool vertical_line = (b.axis == 0);
        const double center_x = ProjectX(tx, b.bounds.x + b.bounds.width * 0.5);
        const double center_y = ProjectY(tx, b.bounds.y + b.bounds.height * 0.5);

        ProjectedSeam seam;
        seam.seam_id = b.id;
        seam.parent_id = b.parent;
        seam.vertical_line = vertical_line;
        seam.seam_w = kSeamBadgeSize;
        seam.seam_h = kSeamBadgeSize;
        seam.pos_x = std::clamp(std::round(center_x - kSeamBadgeSize * 0.5), 0.0,
                                kCanvasWidth - kSeamBadgeSize);
        seam.pos_y = std::clamp(std::round(center_y - kSeamBadgeSize * 0.5), 0.0,
                                kCanvasHeight - kSeamBadgeSize);

        if (const auto it = node_bounds_.find(b.parent); it != node_bounds_.end()) {
            const auto &parent_rect = it->second;
            if (vertical_line) {
                seam.parent_canvas_origin = ProjectX(tx, parent_rect.x);
                seam.parent_canvas_extent = std::max(1.0, parent_rect.width * tx.scale);
            } else {
                seam.parent_canvas_origin = ProjectY(tx, parent_rect.y);
                seam.parent_canvas_extent = std::max(1.0, parent_rect.height * tx.scale);
            }
        }
        seams_.push_back(seam);
    }

    summary_text_ = "Space " + active_workspace_name_;
}

std::string BlueprintModel::NextWorkspaceName() const
{
    int highest = 0;
    for (const auto &ws : workspaces_) {
        int num = 0;
        const auto [ptr, ec] =
            std::from_chars(ws.name.data(), ws.name.data() + ws.name.size(), num);
        if (ec == std::errc{} && ptr == ws.name.data() + ws.name.size()) {
            highest = std::max(highest, num);
        }
    }
    return std::to_string(std::max(1, highest + 1));
}

std::optional<std::string> BlueprintModel::WorkspaceNameById(std::uint64_t ws_id) const
{
    for (const auto &ws : workspaces_) {
        if (ws.ws_id == ws_id) {
            return ws.name;
        }
    }
    return std::nullopt;
}

const ProjectedTile *BlueprintModel::FindTileAtCanvas(double canvas_x,
                                                      double canvas_y) const noexcept
{
    for (const auto &tile : tiles_) {
        if (canvas_x >= tile.pos_x && canvas_x <= tile.pos_x + tile.tile_w &&
            canvas_y >= tile.pos_y && canvas_y <= tile.pos_y + tile.tile_h) {
            return &tile;
        }
    }
    return nullptr;
}

const ProjectedSeam *BlueprintModel::FindSeamAtCanvas(double canvas_x,
                                                      double canvas_y) const noexcept
{
    for (const auto &seam : seams_) {
        if (canvas_x >= seam.pos_x && canvas_x <= seam.pos_x + seam.seam_w &&
            canvas_y >= seam.pos_y && canvas_y <= seam.pos_y + seam.seam_h) {
            return &seam;
        }
    }
    return nullptr;
}

BlueprintDropZone BlueprintModel::DropZoneForPoint(const ProjectedTile &tile, double canvas_x,
                                                   double canvas_y) noexcept
{
    const double rx = (canvas_x - tile.pos_x) / std::max(1.0, tile.tile_w);
    const double ry = (canvas_y - tile.pos_y) / std::max(1.0, tile.tile_h);

    if (rx < kDropEdgeFraction) {
        return BlueprintDropZone::Left;
    }
    if (rx > 1.0 - kDropEdgeFraction) {
        return BlueprintDropZone::Right;
    }
    if (ry < kDropEdgeFraction) {
        return BlueprintDropZone::Up;
    }
    if (ry > 1.0 - kDropEdgeFraction) {
        return BlueprintDropZone::Down;
    }
    return BlueprintDropZone::Center;
}

double BlueprintModel::SeamRatioForPoint(const ProjectedSeam &seam, double canvas_x,
                                         double canvas_y) noexcept
{
    const double coord = seam.vertical_line ? canvas_x : canvas_y;
    double ratio = (coord - seam.parent_canvas_origin) / std::max(1.0, seam.parent_canvas_extent);
    ratio = std::clamp(ratio, 0.15, 0.85);

    for (const double snap : kMagneticRatios) {
        if (std::abs(ratio - snap) <= kSnapThreshold) {
            return snap;
        }
    }
    return ratio;
}

bool HasWorkspaceName(const std::vector<WorkspaceEntry> &entries, std::string_view name) noexcept
{
    for (const auto &entry : entries) {
        if (entry.name == name) {
            return true;
        }
    }
    return false;
}

bool WorkspaceNameLess(const WorkspaceEntry &a, const WorkspaceEntry &b) noexcept
{
    int na = 0;
    int nb = 0;
    const auto ra = std::from_chars(a.name.data(), a.name.data() + a.name.size(), na);
    const auto rb = std::from_chars(b.name.data(), b.name.data() + b.name.size(), nb);
    if (ra.ec == std::errc{} && rb.ec == std::errc{}) {
        return na < nb;
    }
    return a.name < b.name;
}

} // namespace prism::topbar
