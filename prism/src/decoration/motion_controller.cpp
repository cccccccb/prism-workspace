#include "prism/decoration/motion_controller.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace prism::decoration {
namespace {

constexpr std::uint64_t kMaxSpringDurationNs = 2'000'000'000ULL;

animation::MotionSpec BuildMotionSpec(const MotionCurveSpec &spec, bool normalized) noexcept
{
    if (spec.engine == MotionEngine::None) {
        return animation::MotionSpec{};
    }

    if (spec.engine == MotionEngine::Spring) {
        animation::SpringSpec spring;
        spring.angular_frequency_rad_per_sec =
            std::sqrt(std::max(1.0, static_cast<double>(spec.stiffness)));
        spring.damping_ratio = std::clamp(static_cast<double>(spec.damping), 0.05, 4.0);
        spring.position_epsilon = normalized ? 1e-3 : 0.05;
        spring.velocity_epsilon = normalized ? 5e-3 : 0.1;
        spring.max_duration_ns = kMaxSpringDurationNs;
        spring.delay_ns = 0;
        return animation::MotionSpec::FromSpring(spring);
    }

    const double clamped_ms = std::clamp(static_cast<double>(spec.duration_ms), 0.0, 10000.0);
    const auto duration_ns = static_cast<std::uint64_t>(std::llround(clamped_ms * 1'000'000.0));
    const animation::CubicBezierSpec bezier{
        std::clamp(static_cast<double>(spec.bezier_x1), 0.0, 1.0),
        static_cast<double>(spec.bezier_y1),
        std::clamp(static_cast<double>(spec.bezier_x2), 0.0, 1.0),
        static_cast<double>(spec.bezier_y2),
    };
    return animation::MotionSpec::FromDuration(
        {duration_ns, 0, animation::Easing::CubicBezier, bezier});
}

void SnapChannel(animation::ScalarTimeline &timeline, double value, std::uint64_t now_ns) noexcept
{
    if (timeline.State() == animation::MotionState::Idle) {
        timeline.StartAt(value, value, 0.0, animation::MotionSpec{}, now_ns);
    } else {
        timeline.RestartAt(value, value, 0.0, animation::MotionSpec{}, now_ns);
    }
    (void)timeline.SampleAt(now_ns);
}

void RetargetChannel(animation::ScalarTimeline &timeline, double current, double target,
                     const animation::MotionSpec &motion, std::uint64_t now_ns) noexcept
{
    if (timeline.State() == animation::MotionState::Idle) {
        timeline.StartAt(current, target, 0.0, motion, now_ns);
    } else if (timeline.State() == animation::MotionState::Running) {
        timeline.RetargetAt(target, motion, now_ns);
    } else {
        timeline.RestartAt(current, target, 0.0, motion, now_ns);
    }
    if (motion.IsInstant()) {
        (void)timeline.SampleAt(now_ns);
    }
}

bool ChannelActive(const animation::ScalarTimeline &timeline) noexcept
{
    return timeline.State() == animation::MotionState::Running;
}

} // namespace

void MotionController::StepClock::Advance(float dt_seconds) noexcept
{
    if (!std::isfinite(dt_seconds) || dt_seconds <= 0.0f) {
        return;
    }
    const double clamped = std::min(static_cast<double>(dt_seconds), 1.0);
    const auto delta_ns = static_cast<std::uint64_t>(std::llround(clamped * 1'000'000'000.0));
    if (now_ns_ > std::numeric_limits<std::uint64_t>::max() - delta_ns) {
        now_ns_ = std::numeric_limits<std::uint64_t>::max();
    } else {
        now_ns_ += delta_ns;
    }
}

MotionController::MotionController()
    : x_(clock_), y_(clock_), w_(clock_), h_(clock_), fold_(clock_), fs_(clock_), focus_(clock_)
{
    SnapChannel(fold_, 0.0, clock_.NowNs());
    SnapChannel(fs_, 0.0, clock_.NowNs());
    SnapChannel(focus_, 0.0, clock_.NowNs());
}

void MotionController::SnapToBounds(core::Rect bounds)
{
    current_bounds_ = bounds;
    target_bounds_ = bounds;

    const std::uint64_t now_ns = clock_.NowNs();
    SnapChannel(x_, bounds.x, now_ns);
    SnapChannel(y_, bounds.y, now_ns);
    SnapChannel(w_, bounds.width, now_ns);
    SnapChannel(h_, bounds.height, now_ns);

    is_animating_ = ChannelActive(fold_) || ChannelActive(fs_) || ChannelActive(focus_);
}

void MotionController::AnimateToBounds(core::Rect target, const MotionCurveSpec &spec)
{
    target_bounds_ = target;

    const auto motion = BuildMotionSpec(spec, false);
    if (motion.IsInstant()) {
        SnapToBounds(target);
        return;
    }

    const std::uint64_t now_ns = clock_.NowNs();
    RetargetChannel(x_, current_bounds_.x, target.x, motion, now_ns);
    RetargetChannel(y_, current_bounds_.y, target.y, motion, now_ns);
    RetargetChannel(w_, current_bounds_.width, target.width, motion, now_ns);
    RetargetChannel(h_, current_bounds_.height, target.height, motion, now_ns);

    is_animating_ = ChannelActive(x_) || ChannelActive(y_) || ChannelActive(w_) ||
                    ChannelActive(h_) || ChannelActive(fold_) || ChannelActive(fs_) ||
                    ChannelActive(focus_);
}

void MotionController::SetFolded(bool folded, const MotionCurveSpec &spec)
{
    if (is_folded_ == folded && !ChannelActive(fold_)) {
        return;
    }
    is_folded_ = folded;
    const double target_val = folded ? 1.0 : 0.0;
    const std::uint64_t now_ns = clock_.NowNs();
    const auto motion = BuildMotionSpec(spec, true);

    RetargetChannel(fold_, fold_value_, target_val, motion, now_ns);
    fold_value_ = static_cast<float>(fold_.SampleAt(now_ns).value);
    is_animating_ = is_animating_ || ChannelActive(fold_);
}

void MotionController::SetFullscreen(bool fullscreen, core::Rect screen_bounds,
                                     const MotionCurveSpec &spec)
{
    if (is_fullscreen_ == fullscreen && !ChannelActive(fs_)) {
        return;
    }

    if (fullscreen && !is_fullscreen_) {
        pre_fullscreen_bounds_ = target_bounds_;
        AnimateToBounds(screen_bounds, spec);
    } else if (!fullscreen && is_fullscreen_) {
        AnimateToBounds(pre_fullscreen_bounds_, spec);
    }

    is_fullscreen_ = fullscreen;
    const double target_val = fullscreen ? 1.0 : 0.0;
    const std::uint64_t now_ns = clock_.NowNs();
    const auto motion = BuildMotionSpec(spec, true);

    RetargetChannel(fs_, fs_value_, target_val, motion, now_ns);
    fs_value_ = static_cast<float>(fs_.SampleAt(now_ns).value);
    is_animating_ = is_animating_ || ChannelActive(fs_);
}

void MotionController::SetFocused(bool focused, const MotionCurveSpec &spec)
{
    const float target_f = focused ? 1.0f : 0.0f;
    if (is_focused_ == focused && !ChannelActive(focus_) &&
        std::abs(focus_value_ - target_f) < 1e-4f) {
        return;
    }
    is_focused_ = focused;
    const std::uint64_t now_ns = clock_.NowNs();
    const auto motion = BuildMotionSpec(spec, true);

    RetargetChannel(focus_, focus_value_, static_cast<double>(target_f), motion, now_ns);
    focus_value_ = static_cast<float>(focus_.SampleAt(now_ns).value);
    is_animating_ = is_animating_ || ChannelActive(focus_);
}

bool MotionController::Step(float dt)
{
    if (!is_animating_) {
        return false;
    }

    clock_.Advance(dt);
    const std::uint64_t now_ns = clock_.NowNs();

    bool still_running = false;
    if (ChannelActive(x_)) {
        const auto s = x_.SampleAt(now_ns);
        current_bounds_.x = static_cast<float>(s.value);
        still_running |= (s.state == animation::MotionState::Running);
    }
    if (ChannelActive(y_)) {
        const auto s = y_.SampleAt(now_ns);
        current_bounds_.y = static_cast<float>(s.value);
        still_running |= (s.state == animation::MotionState::Running);
    }
    if (ChannelActive(w_)) {
        const auto s = w_.SampleAt(now_ns);
        current_bounds_.width = std::max(1.0f, static_cast<float>(s.value));
        still_running |= (s.state == animation::MotionState::Running);
    }
    if (ChannelActive(h_)) {
        const auto s = h_.SampleAt(now_ns);
        current_bounds_.height = std::max(1.0f, static_cast<float>(s.value));
        still_running |= (s.state == animation::MotionState::Running);
    }
    if (ChannelActive(fold_)) {
        const auto s = fold_.SampleAt(now_ns);
        fold_value_ = static_cast<float>(s.value);
        still_running |= (s.state == animation::MotionState::Running);
    }
    if (ChannelActive(fs_)) {
        const auto s = fs_.SampleAt(now_ns);
        fs_value_ = static_cast<float>(s.value);
        still_running |= (s.state == animation::MotionState::Running);
    }
    if (ChannelActive(focus_)) {
        const auto s = focus_.SampleAt(now_ns);
        focus_value_ = static_cast<float>(s.value);
        still_running |= (s.state == animation::MotionState::Running);
    }

    is_animating_ = still_running;
    return is_animating_;
}

core::Rect MotionController::GetVisualBounds(float header_height, float border_width) const
{
    core::Rect b = current_bounds_;
    const float fold_r = GetFoldRatio();
    if (fold_r > 0.001f) {
        const float min_h = header_height + 2.0f * border_width;
        b.height = b.height + (min_h - b.height) * fold_r;
    }
    return b;
}

float MotionController::GetFoldRatio() const
{
    return std::clamp(fold_value_, 0.0f, 1.0f);
}

float MotionController::GetFullscreenRatio() const
{
    return std::clamp(fs_value_, 0.0f, 1.0f);
}

float MotionController::GetFocusRatio() const
{
    return std::clamp(focus_value_, 0.0f, 1.0f);
}

float MotionController::GetContentAlpha() const
{
    return std::clamp(1.0f - GetFoldRatio(), 0.0f, 1.0f);
}

} // namespace prism::decoration
