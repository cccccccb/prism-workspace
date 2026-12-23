#pragma once

#include "prism/animation/timeline.hpp"
#include "prism/core/types.hpp"
#include "prism/decoration/tiling_decoration_spec.hpp"
#include <cstdint>

namespace prism::decoration {

enum class MotionType { None, SplitMove, Fold, Fullscreen, Focus };

/**
 * @brief Window Motion Controller backed by prism::animation::ScalarTimeline.
 *
 * Orchestrates multi-channel kinetic animations for a window decorator:
 * - 4-axis geometry timelines (split / tile slide / reorder)
 * - Fold & roll-up timeline (collapse to titlebar)
 * - Fullscreen timeline (expand to screen & restore)
 * - Focus highlight interpolation
 */
class MotionController {
public:
    MotionController();
    MotionController(const MotionController &) = delete;
    MotionController &operator=(const MotionController &) = delete;

    void SnapToBounds(core::Rect bounds);
    void AnimateToBounds(core::Rect target, const MotionCurveSpec &spec);
    void SetFolded(bool folded, const MotionCurveSpec &spec);
    void SetFullscreen(bool fullscreen, core::Rect screen_bounds, const MotionCurveSpec &spec);
    void SetFocused(bool focused, const MotionCurveSpec &spec);

    // Advances the internal monotonic clock by dt (seconds). Returns true while animating.
    bool Step(float dt);

    // Visual State Queries
    core::Rect GetVisualBounds(float header_height, float border_width) const;

    core::Rect GetTargetBounds() const
    {
        return target_bounds_;
    }

    float GetFoldRatio() const;
    float GetFullscreenRatio() const;
    float GetFocusRatio() const;
    float GetContentAlpha() const;

    bool IsFolded() const
    {
        return is_folded_;
    }

    bool IsFullscreen() const
    {
        return is_fullscreen_;
    }

    bool IsFocused() const
    {
        return is_focused_;
    }

    bool IsAnimating() const
    {
        return is_animating_;
    }

private:
    class StepClock final : public animation::AnimationClock {
    public:
        std::uint64_t NowNs() const noexcept override
        {
            return now_ns_;
        }

        void Advance(float dt_seconds) noexcept;

    private:
        std::uint64_t now_ns_{0};
    };

    StepClock clock_;
    core::Rect current_bounds_{0, 0, 0, 0};
    core::Rect target_bounds_{0, 0, 0, 0};
    core::Rect pre_fullscreen_bounds_{0, 0, 0, 0};

    animation::ScalarTimeline x_;
    animation::ScalarTimeline y_;
    animation::ScalarTimeline w_;
    animation::ScalarTimeline h_;

    animation::ScalarTimeline fold_;
    float fold_value_{0.0f};
    bool is_folded_{false};

    animation::ScalarTimeline fs_;
    float fs_value_{0.0f};
    bool is_fullscreen_{false};

    animation::ScalarTimeline focus_;
    float focus_value_{0.0f};
    bool is_focused_{false};

    bool is_animating_{false};
};

} // namespace prism::decoration
