#pragma once

#include "prism/animation/timeline.hpp"
#include "prism/contracts/motion.hpp"

namespace prism::animation {

inline MotionSpec ToMotionSpec(const contracts::MotionTransition &transition) noexcept
{
    const MonotonicTimeNs delay_ns = static_cast<MonotonicTimeNs>(transition.delay_ms) * 1'000'000;
    if (transition.kind == contracts::MotionKind::Spring) {
        const MonotonicTimeNs max_ns =
            static_cast<MonotonicTimeNs>(transition.max_duration_ms) * 1'000'000;
        return MotionSpec::FromSpring(SpringSpec::FromResponse(
            transition.response_ms, transition.damping_ratio, delay_ns, max_ns));
    }

    DurationSpec spec;
    spec.duration_ns = static_cast<MonotonicTimeNs>(transition.duration_ms) * 1'000'000;
    spec.delay_ns = delay_ns;
    spec.easing = static_cast<Easing>(transition.easing);
    spec.bezier = {transition.bezier.x1, transition.bezier.y1, transition.bezier.x2,
                   transition.bezier.y2};
    return MotionSpec::FromDuration(spec);
}

} // namespace prism::animation
