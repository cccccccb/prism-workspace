#include "prism/animation/motion_adapter.hpp"
#include "prism/runtime/scene_snapshot.hpp"
#include "scene_p.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <new>
#include <stdexcept>

namespace prism::runtime {
namespace {
constexpr std::uint64_t kMinimumWakeNs = 1'000'000;

const animation::SystemAnimationClock &DefaultClock()
{
    static const animation::SystemAnimationClock clock;
    return clock;
}

double SrgbToLinear(std::uint8_t channel)
{
    const double value = static_cast<double>(channel) / 255.0;
    return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
}

std::uint8_t LinearToSrgb(double value)
{
    value = std::clamp(value, 0.0, 1.0);
    const double encoded =
        value <= 0.0031308 ? value * 12.92 : 1.055 * std::pow(value, 1.0 / 2.4) - 0.055;
    return static_cast<std::uint8_t>(std::lround(encoded * 255.0));
}

contracts::Color BlendColor(contracts::Color from, contracts::Color target, double progress)
{
    progress = std::clamp(progress, 0.0, 1.0);
    const double from_alpha = static_cast<double>(from.a) / 255.0;
    const double target_alpha = static_cast<double>(target.a) / 255.0;
    const double alpha = std::lerp(from_alpha, target_alpha, progress);
    const auto component = [from_alpha, target_alpha, alpha, progress](std::uint8_t start,
                                                                       std::uint8_t end) {
        if (alpha <= 0.0) {
            return std::uint8_t{};
        }
        const double premultiplied =
            std::lerp(SrgbToLinear(start) * from_alpha, SrgbToLinear(end) * target_alpha, progress);
        return LinearToSrgb(premultiplied / alpha);
    };

    return {component(from.r, target.r), component(from.g, target.g), component(from.b, target.b),
            static_cast<std::uint8_t>(std::lround(std::clamp(alpha, 0.0, 1.0) * 255.0))};
}

bool PropertyAffectsLayout(DslProperty property) noexcept
{
    return Has(ui::MetaOf(property).dirty, Dirty::Layout);
}

bool CrossesLayoutSentinel(DslProperty property, const PropertyValue &from,
                           const PropertyValue &target) noexcept
{
    const auto *a = std::get_if<double>(&from);
    const auto *b = std::get_if<double>(&target);
    if (!a || !b) {
        return false;
    }
    if (property == DslProperty::Width || property == DslProperty::Height) {
        return *a <= 0.0 || *b <= 0.0;
    }
    if (property == DslProperty::PaddingX || property == DslProperty::PaddingY) {
        return *a < 0.0 || *b < 0.0;
    }
    return false;
}

animation::MotionSpec ResolveMotion(const TransitionSpec &spec,
                                    const std::optional<contracts::ThemeSnapshot> &theme)
{
    if (theme && contracts::IsReducedMotion(theme->motion)) {
        return animation::MotionSpec{};
    }
    if (!spec.motion.empty() && theme) {
        const auto *entry = contracts::FindMotion(theme->motion, spec.motion);
        if (entry) {
            return animation::ToMotionSpec(*entry);
        }
    }
    return animation::MotionSpec::FromDuration(
        {static_cast<std::uint64_t>(spec.duration_ms) * 1'000'000, 0, spec.easing, {}});
}
} // namespace

PropertyValue Scene::AnimationState::Track::Evaluate(const animation::MotionSample &sample) const
{
    if (sample.state == animation::MotionState::Finished || !std::isfinite(sample.value)) {
        return target;
    }

    if (value_space) {
        return scene_detail::ClampScalarProperty(property, sample.value);
    }

    if (sample.value <= 0.0) {
        return from;
    }
    if (sample.value >= 1.0) {
        return target;
    }
    if (std::holds_alternative<contracts::Color>(from)) {
        return BlendColor(std::get<contracts::Color>(from), std::get<contracts::Color>(target),
                          sample.value);
    }
    return target;
}

void Scene::EnableAnimations(const animation::AnimationClock *clock)
{
    const auto &selected = clock ? *clock : DefaultClock();
    if (animation_state_) {
        if (&animation_state_->clock != &selected) {
            throw std::logic_error("Cannot change an active Scene animation clock");
        }
        return;
    }

    animation_state_ = std::make_unique<AnimationState>(selected);
}

bool Scene::HasActiveAnimations() const noexcept
{
    return animation_state_ &&
           (!animation_state_->tracks.empty() || !animation_state_->text_transitions.empty() ||
            !animation_state_->exit_ghosts.empty() || animation_state_->HasRunningMagnifyWaves() ||
            animation_state_->HasRunningReactiveBehaviors());
}

std::uint64_t Scene::AnimationNowNs() const noexcept
{
    return AnimationClockSource().NowNs();
}

const animation::AnimationClock &Scene::AnimationClockSource() const noexcept
{
    return animation_state_ ? animation_state_->clock : DefaultClock();
}

void Scene::RecordAnimationSample(std::uint64_t now) noexcept
{
    if (animation_sample_.revision != std::numeric_limits<std::uint64_t>::max()) {
        ++animation_sample_.revision;
    }
    animation_sample_.time_ns = now;
}

bool Scene::RetargetPresentation(Node &node, DslProperty property, const PropertyValue &previous,
                                 const PropertyValue &target, std::uint64_t now)
{
    if (!animation_state_ || !IsVisible(node) || property == DslProperty::Text ||
        CrossesLayoutSentinel(property, previous, target)) {
        return false;
    }

    const AnimationState::Key key{node.id.index, property};
    auto found = animation_state_->tracks.find(key);
    if (found != animation_state_->tracks.end() && found->second->node != node.id) {
        animation_state_->tracks.erase(found);
        found = animation_state_->tracks.end();
    }

    const auto *spec =
        scene_detail::FindTransitionSpec(node.Content().descriptor->transitions, property);
    if (!spec) {
        if (found != animation_state_->tracks.end()) {
            animation_state_->tracks.erase(found);
        }
        return false;
    }
    const auto motion = ResolveMotion(*spec, theme_);
    if (motion.IsInstant()) {
        if (found != animation_state_->tracks.end()) {
            animation_state_->tracks.erase(found);
        }
        return false;
    }

    PropertyValue visual = previous;
    double raw_scalar = 0.0;
    double current_velocity = 0.0;
    bool scalar_clamped = false;
    if (found != animation_state_->tracks.end()) {
        auto &old = *found->second;
        const auto sample = old.progress.SampleAt(now);
        visual = old.Evaluate(sample);
        raw_scalar = sample.value;
        current_velocity = sample.velocity;
        if (old.value_space && std::holds_alternative<double>(visual)) {
            scalar_clamped = std::abs(raw_scalar - std::get<double>(visual)) > 1e-9;
        }
        if (old.presented != visual) {
            old.presented = visual;
            ++node.revision;
            if (PropertyAffectsLayout(property)) {
                input_dirty_ = true;
                Invalidate(Dirty::Layout | Dirty::Paint | Dirty::Composite);
            } else {
                Invalidate(Dirty::Paint);
            }
            RecordAnimationSample(now);
        }
    }

    const bool scalar_pair =
        std::holds_alternative<double>(visual) && std::holds_alternative<double>(target);
    if (visual == target &&
        (!scalar_pair || scalar_clamped || std::abs(current_velocity) <= 1e-6)) {
        if (found != animation_state_->tracks.end()) {
            animation_state_->tracks.erase(found);
        }
        return false;
    }

    if (found == animation_state_->tracks.end()) {
        auto track = std::make_unique<AnimationState::Track>(animation_state_->clock, node.id,
                                                             property, visual, target);
        const bool started =
            track->value_space ? track->progress.StartAt(std::get<double>(visual),
                                                         std::get<double>(target), 0.0, motion, now)
                               : track->progress.StartAt(0.0, 1.0, 0.0, motion, now);
        if (!started) {
            return false;
        }
        animation_state_->tracks.emplace(key, std::move(track));
    } else {
        auto &track = *found->second;
        track.from = visual;
        track.target = target;
        track.presented = visual;
        track.value_space = scalar_pair;
        if (track.value_space) {
            const double target_d = std::get<double>(target);
            const auto result =
                scalar_clamped
                    ? track.progress.RestartAt(std::get<double>(visual), target_d, 0.0, motion, now)
                    : track.progress.RetargetAt(target_d, motion, now);
            if (!result.accepted || track.progress.State() != animation::MotionState::Running) {
                animation_state_->tracks.erase(found);
                return false;
            }
        } else {
            track.progress.RestartAt(0.0, 1.0, 0.0, motion, now);
        }
    }
    if (PropertyAffectsLayout(property)) {
        ++node.revision;
        input_dirty_ = true;
        Invalidate(Dirty::Layout | Dirty::Paint | Dirty::Composite);
        RecordAnimationSample(now);
    }
    return true;
}

bool Scene::AdvanceAnimations(std::uint64_t now)
{
    ResolveStateTargets(now, true);

    if (!animation_state_) {
        return false;
    }

    bool changed = false;
    bool layout_changed = false;
    for (auto it = animation_state_->tracks.begin(); it != animation_state_->tracks.end();) {
        auto &track = *it->second;
        const bool affects_layout = PropertyAffectsLayout(track.property);
        Node *node = EditNode(track.node);
        if (!node || !IsVisible(*node)) {
            if (affects_layout) {
                layout_changed = true;
            }
            it = animation_state_->tracks.erase(it);
            continue;
        }

        const auto sample = track.progress.SampleAt(now);
        const auto visual = track.Evaluate(sample);
        if (track.presented != visual) {
            track.presented = visual;
            ++node->revision;
            changed = true;
            if (affects_layout) {
                layout_changed = true;
            }
        }
        if (sample.state == animation::MotionState::Finished ||
            sample.state == animation::MotionState::Cancelled) {
            if (affects_layout) {
                layout_changed = true;
            }
            it = animation_state_->tracks.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = animation_state_->text_transitions.begin();
         it != animation_state_->text_transitions.end();) {
        auto &tr = *it->second;
        Node *node = EditNode(tr.node);
        if (!node || !IsVisible(*node) || node->Content().kind != Kind::Text ||
            node->Content().style.text_motion == contracts::TextMotion::None) {
            if (node && IsVisible(*node)) {
                ++node->revision;
                changed = true;
            }
            it = animation_state_->text_transitions.erase(it);
            continue;
        }

        const auto sample = tr.progress.SampleAt(now);
        const double next =
            (sample.state == animation::MotionState::Finished || !std::isfinite(sample.value))
                ? 1.0
                : sample.value;
        if (std::abs(next - tr.presented_progress) > 1e-4) {
            tr.presented_progress = next;
            ++node->revision;
            changed = true;
        }
        if (sample.state == animation::MotionState::Finished ||
            sample.state == animation::MotionState::Cancelled) {
            ++node->revision;
            it = animation_state_->text_transitions.erase(it);
            changed = true;
        } else {
            ++it;
        }
    }
    for (auto it = animation_state_->exit_ghosts.begin();
         it != animation_state_->exit_ghosts.end();) {
        bool ghost_changed = false;
        const bool running = (*it)->Advance(now, ghost_changed);
        if (ghost_changed) {
            changed = true;
        }
        if (!running) {
            it = animation_state_->exit_ghosts.erase(it);
            changed = true;
        } else {
            ++it;
        }
    }
    if (animation_state_->AdvanceMagnifyWaves(*this, now)) {
        layout_changed = true;
        changed = true;
    }
    if (animation_state_->AdvanceReactiveBehaviors(*this, now, layout_changed)) {
        changed = true;
    }
    if (layout_changed) {
        input_dirty_ = true;
        Invalidate(Dirty::Layout | Dirty::Paint | Dirty::Composite);
        RecordAnimationSample(now);
        changed = true;
    } else if (changed) {
        Invalidate(Dirty::Paint);
        RecordAnimationSample(now);
    }
    return changed;
}

std::optional<std::uint64_t> Scene::NextAnimationDeadlineNs(std::uint64_t now) const noexcept
{
    if (!HasActiveAnimations()) {
        return std::nullopt;
    }

    std::uint64_t next = std::numeric_limits<std::uint64_t>::max();
    for (const auto &[key, owned] : animation_state_->tracks) {
        (void)key;
        const auto end = owned->progress.CompletionDeadlineNs();
        const auto fallback = scene_detail::AddSaturated(now, scene_detail::kFallbackSampleNs);
        const auto candidate = end ? std::min(*end, fallback) : fallback;
        next = std::min(next, candidate);
    }
    for (const auto &[key, owned] : animation_state_->text_transitions) {
        (void)key;
        const auto end = owned->progress.CompletionDeadlineNs();
        const auto fallback = scene_detail::AddSaturated(now, scene_detail::kFallbackSampleNs);
        const auto candidate = end ? std::min(*end, fallback) : fallback;
        next = std::min(next, candidate);
    }
    for (const auto &ghost : animation_state_->exit_ghosts) {
        ghost->UpdateDeadline(now, next);
    }
    animation_state_->UpdateMagnifyDeadlines(now, next);
    animation_state_->UpdateReactiveDeadlines(now, next);
    return next == std::numeric_limits<std::uint64_t>::max()
               ? std::optional<std::uint64_t>(scene_detail::AddSaturated(now, kMinimumWakeNs))
               : std::optional<std::uint64_t>(next);
}

bool Scene::HasPresentationTransition(const Node &node, DslProperty property) const noexcept
{
    if (!animation_state_) {
        return false;
    }
    const auto *spec =
        scene_detail::FindTransitionSpec(node.Content().descriptor->transitions, property);
    return spec && !ResolveMotion(*spec, theme_).IsInstant();
}

void Scene::ApplyPresentation(const Node &node, SnapshotNode &snapshot) const
{
    snapshot.presentation = node.Content().presentation;
    snapshot.presentation_scope_override = node.Content().presentation_scope_override;
    snapshot.axis_magnify_scale = 1.0;

    for (const auto &value : node.state_values) {
        ApplySnapshotProperty(snapshot, value.id, value.value);
    }

    if (!animation_state_) {
        return;
    }

    const auto begin =
        animation_state_->tracks.lower_bound({node.id.index, static_cast<DslProperty>(0)});
    for (auto it = begin; it != animation_state_->tracks.end() && it->first.first == node.id.index;
         ++it) {
        if (it->second->node == node.id) {
            ApplySnapshotProperty(snapshot, it->second->property, it->second->presented);
        }
    }
    if (const auto it = animation_state_->text_transitions.find(node.id.index);
        it != animation_state_->text_transitions.end() && it->second->node == node.id) {
        snapshot.text_transition = {it->second->data, it->second->presented_progress};
    }
    animation_state_->ApplyChildMagnify(node, snapshot);
    animation_state_->ApplyReactiveOverrides(node, snapshot);
}

void Scene::CancelAnimations() noexcept
{
    if (!animation_state_) {
        return;
    }

    bool changed = !animation_state_->exit_ghosts.empty();
    animation_state_->exit_ghosts.clear();
    for (const auto &[key, owned] : animation_state_->text_transitions) {
        (void)key;
        if (Node *node = EditNode(owned->node); node && IsVisible(*node)) {
            ++node->revision;
            changed = true;
        }
    }
    animation_state_->text_transitions.clear();
    bool layout_changed = animation_state_->ClearMagnifyWaves(*this);
    layout_changed = animation_state_->ClearReactiveBehaviors(*this) || layout_changed;
    for (const auto &[key, owned] : animation_state_->tracks) {
        (void)key;
        Node *node = EditNode(owned->node);
        if (node && IsVisible(*node) &&
            owned->presented != EffectiveProperty(*node, owned->property)) {
            ++node->revision;
            if (PropertyAffectsLayout(owned->property)) {
                layout_changed = true;
            }
            changed = true;
        }
    }
    if (layout_changed) {
        input_dirty_ = true;
        Invalidate(Dirty::Layout | Dirty::Paint | Dirty::Composite);
        RecordAnimationSample(animation_state_->clock.NowNs());
    } else if (changed) {
        Invalidate(Dirty::Paint);
        RecordAnimationSample(animation_state_->clock.NowNs());
    }
    animation_state_->tracks.clear();
}

void Scene::CancelHiddenAnimations() noexcept
{
    if (!animation_state_) {
        return;
    }

    bool layout_changed = false;
    for (auto it = animation_state_->tracks.begin(); it != animation_state_->tracks.end();) {
        const Node *node = Find(it->second->node);
        if (!node || !IsVisible(*node)) {
            if (PropertyAffectsLayout(it->second->property)) {
                layout_changed = true;
            }
            it = animation_state_->tracks.erase(it);
        } else {
            ++it;
        }
    }
    if (layout_changed) {
        input_dirty_ = true;
        Invalidate(Dirty::Layout | Dirty::Paint | Dirty::Composite);
    }
    for (auto it = animation_state_->text_transitions.begin();
         it != animation_state_->text_transitions.end();) {
        const Node *node = Find(it->second->node);
        if (!node || !IsVisible(*node)) {
            it = animation_state_->text_transitions.erase(it);
        } else {
            ++it;
        }
    }
}

void Scene::ReconcileCommittedAnimations(
    const std::vector<std::pair<Node *, Node *>> &pairs) noexcept
{
    if (!animation_state_) {
        return;
    }

    const auto now = animation_state_->clock.NowNs();
    for (const auto &[live, previous] : pairs) {
        for (const auto &spec : live->Content().descriptor->transitions) {
            if (IsStateProperty(*live, spec.property)) {
                continue;
            }
            if (spec.property == DslProperty::Text) {
                if (live->Content().kind == Kind::Text &&
                    live->Content().style.text_motion != contracts::TextMotion::None &&
                    previous->Content().text != live->Content().text) {
                    try {
                        if (animation_state_->StartTextTransition(
                                theme_, *live, previous->Content().text,
                                previous->layout.ShareShape(), previous->layout.ShapeDirty(),
                                now)) {
                            ++live->revision;
                            Invalidate(Dirty::Paint);
                            RecordAnimationSample(now);
                        }
                    } catch (const std::bad_alloc &) {
                        animation_state_->text_transitions.erase(live->id.index);
                    }
                }
                continue;
            }
            const auto old_value = CurrentProperty(*previous, spec.property);
            const auto target = CurrentProperty(*live, spec.property);
            if (old_value == target) {
                continue;
            }

            try {
                (void)RetargetPresentation(*live, spec.property, old_value, target, now);
            } catch (const std::bad_alloc &) {
                animation_state_->tracks.erase({live->id.index, spec.property});
            }
        }
    }
}

void Scene::DropAnimationsForNodes(const std::vector<const Node *> &nodes) noexcept
{
    if (!animation_state_) {
        return;
    }

    for (const Node *node : nodes) {
        auto it =
            animation_state_->tracks.lower_bound({node->id.index, static_cast<DslProperty>(0)});
        while (it != animation_state_->tracks.end() && it->first.first == node->id.index) {
            if (it->second->node == node->id) {
                it = animation_state_->tracks.erase(it);
            } else {
                ++it;
            }
        }
        if (const auto tit = animation_state_->text_transitions.find(node->id.index);
            tit != animation_state_->text_transitions.end() && tit->second->node == node->id) {
            animation_state_->text_transitions.erase(tit);
        }
    }
    const bool dropped_magnify = animation_state_->DropMagnifyNodes(*this, nodes);
    const bool dropped_reactive = animation_state_->DropReactiveNodes(*this, nodes);
    if (dropped_magnify || dropped_reactive) {
        input_dirty_ = true;
        Invalidate(Dirty::Layout | Dirty::Paint | Dirty::Composite);
    }
}
} // namespace prism::runtime
