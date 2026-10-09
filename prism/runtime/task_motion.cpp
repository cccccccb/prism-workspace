#include "prism/runtime/task_motion.hpp"

#include <cmath>
#include <stdexcept>

namespace prism::runtime {
namespace {
animation::DurationSpec Duration(const contracts::MotionTransition *entry)
{
    if (!entry) {
        return {};
    }

    return {static_cast<std::uint64_t>(entry->duration_ms) * 1'000'000, 0,
            static_cast<animation::Easing>(entry->easing)};
}
} // namespace

TaskMotionSpec ResolveTaskMotionSpec(const contracts::MotionSet &set)
{
    if (set == contracts::MotionSet{}) {
        return {};
    }

    contracts::ValidateMotion(set);

    return {Duration(contracts::FindMotion(set, "task.open")),
            Duration(contracts::FindMotion(set, "task.close")), set.task_geometry};
}

TaskMotionPresentation EvaluateTaskMotionPresentation(const TaskMotionSpec &spec, double reveal)
{
    if (!std::isfinite(reveal) || reveal < 0 || reveal > 1) {
        throw std::invalid_argument("Task reveal must be finite and in [0,1]");
    }

    TaskMotionPresentation result;
    result.panel.opacity = reveal;
    if (!spec.geometry) {
        return result;
    }
    contracts::ValidateTaskMotionGeometry(*spec.geometry);
    const auto &panel = spec.geometry->panel_hidden;
    const auto &owner = spec.geometry->owner_open;
    const auto hidden = 1 - reveal;
    result.panel.translate_x = panel.translate_x * hidden;
    result.panel.translate_y = panel.translate_y * hidden;
    result.panel.scale_x = result.panel.scale_y = 1 + (panel.scale - 1) * hidden;
    result.panel.origin_x = panel.origin_x;
    result.panel.origin_y = panel.origin_y;
    if (spec.geometry->panel_projection) {
        result.panel.rotate_x_degrees = spec.geometry->panel_projection->rotate_x_degrees * hidden;
        result.panel.perspective_distance = spec.geometry->panel_projection->distance;
    }
    result.owner.translate_x = owner.translate_x * reveal;
    result.owner.translate_y = owner.translate_y * reveal;
    result.owner.scale_x = result.owner.scale_y = 1 + (owner.scale - 1) * reveal;
    result.owner.opacity = 1 + (owner.opacity - 1) * reveal;
    result.owner.origin_x = owner.origin_x;
    result.owner.origin_y = owner.origin_y;
    return result;
}

TaskMotionTimeline::TaskMotionTimeline(const animation::AnimationClock &clock) noexcept
    : clock_(clock), timeline_(clock)
{
}

bool TaskMotionTimeline::Begin(double from, double target, animation::DurationSpec spec,
                               TaskPresentationEndpoint endpoint, animation::MonotonicTimeNs now)
{
    const bool accepted = timeline_.State() == animation::MotionState::Idle
                              ? timeline_.StartDurationAt(from, target, spec, now)
                              : timeline_.RestartDurationAt(from, target, spec, now).accepted;
    if (!accepted) {
        return false;
    }

    endpoint_ = endpoint;
    // Instant and already-closed tracks finish immediately. Terminal samples
    // remain classified as Terminal after Scalar's one-shot event is consumed.
    timeline_.SampleAt(now);

    return true;
}

bool TaskMotionTimeline::BeginOpen(const TaskMotionSpec &spec, animation::MonotonicTimeNs now)
{
    return Begin(0, 1, spec.opening, TaskPresentationEndpoint::Open, now);
}

bool TaskMotionTimeline::BeginClose(const TaskMotionSpec &spec, double adopted_reveal,
                                    animation::MonotonicTimeNs now)
{
    if (!std::isfinite(adopted_reveal) || adopted_reveal < 0 || adopted_reveal > 1) {
        return false;
    }

    return Begin(adopted_reveal, 0, spec.closing, TaskPresentationEndpoint::Closed, now);
}

TaskMotionSample TaskMotionTimeline::Sample()
{
    return SampleAt(clock_.NowNs());
}

TaskMotionSample TaskMotionTimeline::SampleAt(animation::MonotonicTimeNs now)
{
    const auto sample = timeline_.SampleAt(now);
    const auto kind = sample.state == animation::MotionState::Running
                          ? TaskPresentationSampleKind::Intermediate
                          : TaskPresentationSampleKind::Terminal;

    return {sample.value, endpoint_, kind, now};
}

bool TaskMotionTimeline::IsActive() const noexcept
{
    return timeline_.State() == animation::MotionState::Running;
}

std::optional<animation::MonotonicTimeNs> TaskMotionTimeline::CompletionDeadlineNs() const noexcept
{
    return timeline_.CompletionDeadlineNs();
}

} // namespace prism::runtime
