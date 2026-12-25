#pragma once

#include "prism/contracts/app_control.h"
#include "prism/protocols/presets.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace prism::desktop {

struct MiniTileRect {
    double x{0.0};
    double y{0.0};
    double w{0.0};
    double h{0.0};
    std::string app_id;

    bool operator==(const MiniTileRect &) const noexcept = default;
};

struct OverviewWorkspaceData {
    std::string name;
    std::string preset_id;
    bool active{false};
    bool empty{true};
    bool removable{false};
    bool can_save{false};
    std::vector<MiniTileRect> tiles;

    bool operator==(const OverviewWorkspaceData &) const noexcept = default;
};

struct OverviewPeekData {
    bool visible{false};
    std::string name;
    double x{0.0};
    double y{0.0};
    double w{0.0};
    double h{0.0};
    bool empty{true};
    std::vector<MiniTileRect> tiles;

    bool operator==(const OverviewPeekData &) const noexcept = default;
};

struct OverviewSnapshotData {
    bool active{false};
    std::string active_workspace_name{"1"};
    std::string active_workspace_preset_id;
    bool active_workspace_empty{true};
    bool active_workspace_can_save{false};

    double search_y{56.0};
    double stage_frame_x{208.0};
    double stage_frame_y{148.0};
    double stage_frame_w{864.0};
    double stage_frame_h{418.0};
    double stage_pill_y{136.0};
    double strip_y{580.0};
    double band_y{640.0};

    OverviewPeekData left_peek{};
    OverviewPeekData right_peek{};
    double right_ghost_x{1104.0};
    double right_ghost_y{172.0};
    double right_ghost_w{220.0};
    double right_ghost_h{366.0};

    std::vector<OverviewWorkspaceData> workspaces;

    bool operator==(const OverviewSnapshotData &) const noexcept = default;
};

class OverviewModel {
public:
    bool Update(const PrismLayoutStateV1 &state);

    const OverviewSnapshotData &Data() const noexcept
    {
        return data_;
    }

    std::vector<proto::presets::PresetNode>
    CapturedNodesForWorkspace(std::string_view workspace_name) const;

private:
    OverviewSnapshotData data_;
    std::unordered_map<std::string, std::vector<proto::presets::PresetNode>> captured_nodes_;
};

} // namespace prism::desktop
