#pragma once

#include "blueprint_model.hpp"
#include "prism/contracts/app_control.h"
#include "prism/contracts/app_module.h"
#include "wm_bridge.hpp"

#include <cstdint>

namespace prism::topbar {

class TopbarGestureController {
public:
    TopbarGestureController(const PrismHostApiV1 *host, const WmBridge &wm,
                            const BlueprintModel &blueprint) noexcept;

    void UpdateGroupTarget(const PrismLayoutStateV1 &state);
    void HandleGesture(const PrismGestureEventV1 &event, std::uint64_t hovered_tile_id);
    void HandleControlResult(const PrismLayoutControlResultV1 &result) noexcept;
    void CancelGroupGesture() noexcept;
    void ResetTarget() noexcept;

    std::uint64_t TargetSession() const noexcept
    {
        return target_.wm_session;
    }

    std::uint64_t Revision() const noexcept
    {
        return revision_;
    }

    std::uint32_t GroupMode() const noexcept
    {
        return mode_;
    }

private:
    void HandleGroupGesture(const PrismGestureEventV1 &event);
    void HandleTileDragGesture(const PrismGestureEventV1 &event, std::uint64_t hovered_tile_id);
    void HandleSeamDragGesture(const PrismGestureEventV1 &event);
    void ClearGroupGesture() noexcept;

    const PrismHostApiV1 *host_{nullptr};
    const WmBridge &wm_;
    const BlueprintModel &blueprint_;

    std::uint64_t revision_{0};
    PrismLayoutTargetV1 target_{};
    std::uint32_t mode_{PRISM_LAYOUT_GROUP_NORMAL_V1};
    std::uint64_t active_gesture_{0};
    PrismLayoutTargetV1 gesture_target_{};
    std::uint32_t gesture_mode_{PRISM_LAYOUT_GROUP_NORMAL_V1};
    bool gesture_ended_{false};

    std::uint64_t drag_tile_gesture_{0};
    std::uint64_t drag_source_node_id_{0};
    std::uint64_t drag_target_node_id_{0};
    double drag_origin_canvas_x_{0.0};
    double drag_origin_canvas_y_{0.0};

    std::uint64_t drag_seam_gesture_{0};
    ProjectedSeam drag_seam_{};
    std::uint64_t last_seam_send_ns_{0};
};

} // namespace prism::topbar
