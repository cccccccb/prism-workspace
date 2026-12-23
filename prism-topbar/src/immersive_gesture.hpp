#pragma once

#include "prism/contracts/app_control.h"
#include "prism/contracts/app_module.h"

#include <cstdint>

namespace prism::topbar {

class ImmersiveGestureController {
public:
    explicit ImmersiveGestureController(const PrismHostApiV1 *host) noexcept;

    void UpdateTarget(const PrismLayoutStateV1 &state);
    void HandleGesture(const PrismGestureEventV1 &event);
    void HandleControlResult(const PrismLayoutControlResultV1 &result) noexcept;
    void Cancel() noexcept;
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
    void ClearActiveGesture() noexcept;

    const PrismHostApiV1 *host_{nullptr};
    std::uint64_t revision_{0};
    PrismLayoutTargetV1 target_{};
    std::uint32_t mode_{PRISM_LAYOUT_GROUP_NORMAL_V1};
    std::uint64_t active_gesture_{0};
    PrismLayoutTargetV1 gesture_target_{};
    std::uint32_t gesture_mode_{PRISM_LAYOUT_GROUP_NORMAL_V1};
    bool gesture_ended_{false};
};

} // namespace prism::topbar
