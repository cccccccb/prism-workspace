#pragma once

#include "prism/contracts/app_control.h"
#include "wm_bridge.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace prism::topbar {

struct ProjectedTile {
    std::uint64_t node_id{0};
    double pos_x{0.0};
    double pos_y{0.0};
    double tile_w{0.0};
    double tile_h{0.0};
    std::string label;
    std::string icon_name;
    bool focused{false};
    bool ai_targeted{false};
};

struct ProjectedSeam {
    std::uint64_t seam_id{0};
    std::uint64_t parent_id{0};
    double pos_x{0.0};
    double pos_y{0.0};
    double seam_w{0.0};
    double seam_h{0.0};
    bool vertical_line{true};
    double parent_canvas_origin{0.0};
    double parent_canvas_extent{1.0};
};

struct WorkspaceEntry {
    std::uint64_t ws_id{0};
    std::string name;
    bool active{false};
};

class BlueprintModel {
public:
    static constexpr double kCanvasWidth = 304.0;
    static constexpr double kCanvasHeight = 148.0;

    void Rebuild(const PrismLayoutStateV1 &state);

    const std::vector<ProjectedTile> &Tiles() const noexcept
    {
        return tiles_;
    }

    const std::vector<ProjectedSeam> &Seams() const noexcept
    {
        return seams_;
    }

    const std::vector<WorkspaceEntry> &Workspaces() const noexcept
    {
        return workspaces_;
    }

    WmPreset ActivePreset() const noexcept
    {
        return active_preset_;
    }

    const std::string &SummaryText() const noexcept
    {
        return summary_text_;
    }

    std::string NextWorkspaceName() const;
    std::optional<std::string> WorkspaceNameById(std::uint64_t ws_id) const;

    const ProjectedTile *FindTileAtCanvas(double canvas_x, double canvas_y) const noexcept;
    const ProjectedSeam *FindSeamAtCanvas(double canvas_x, double canvas_y) const noexcept;

    static BlueprintDropZone DropZoneForPoint(const ProjectedTile &tile, double canvas_x,
                                              double canvas_y) noexcept;
    static double SeamRatioForPoint(const ProjectedSeam &seam, double canvas_x,
                                    double canvas_y) noexcept;
    static std::string_view IconForAppId(std::string_view app_id) noexcept;
    static std::string ShortTileLabel(std::string_view app_id, std::string_view title);

private:
    std::vector<ProjectedTile> tiles_;
    std::vector<ProjectedSeam> seams_;
    std::vector<WorkspaceEntry> workspaces_;
    std::unordered_map<std::uint64_t, PrismLogicalRectV1> node_bounds_;
    WmPreset active_preset_{WmPreset::AutoBsp};
    std::string active_workspace_name_{"1"};
    std::string summary_text_{"Space 1"};
};

} // namespace prism::topbar
