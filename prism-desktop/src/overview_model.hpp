#pragma once

#include "prism/contracts/app_control.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace prism::desktop {

struct MiniTileRect {
    bool valid{false};
    double x{0.0};
    double y{0.0};
    double w{0.0};
    double h{0.0};

    bool operator==(const MiniTileRect &) const noexcept = default;
};

struct OverviewWorkspaceData {
    std::string name;
    bool active{false};
    bool empty{true};
    bool removable{false};
    std::array<MiniTileRect, 4> tiles{};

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
    std::array<MiniTileRect, 4> tiles{};

    bool operator==(const OverviewPeekData &) const noexcept = default;
};

struct OverviewSnapshotData {
    bool active{false};
    std::string active_workspace_name{"1"};
    std::string active_workspace_label{"Workspace 1"};
    bool active_workspace_empty{true};

    double stage_frame_x{208.0};
    double stage_frame_y{112.0};
    double stage_frame_w{864.0};
    double stage_frame_h{418.0};
    double stage_pill_y{101.0};
    double strip_y{572.0};

    OverviewPeekData left_peek{};
    OverviewPeekData right_peek{};
    double right_ghost_x{1104.0};
    double right_ghost_y{138.0};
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

private:
    OverviewSnapshotData data_;
};

} // namespace prism::desktop
