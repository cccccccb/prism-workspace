#include "prism/animation/motion_adapter.hpp"
#include "prism/runtime/scene_snapshot.hpp"
#include "scene_p.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

namespace prism::runtime {
namespace {

constexpr double kMinMagnifiableRestPx = 4.0;
constexpr double kAxisRetargetEpsilon = 0.25;
constexpr double kEngageEdgeMarginPx = 4.0;
constexpr double kVisualEngageMin = -0.06;
constexpr double kVisualEngageMax = 1.15;

animation::MotionSpec ResolveMagnifyMotion(const MagnifySpec &spec,
                                           const std::optional<contracts::ThemeSnapshot> &theme)
{
    if (!theme || contracts::IsReducedMotion(theme->motion) || spec.motion.empty()) {
        return animation::MotionSpec{};
    }
    if (const auto *entry = contracts::FindMotion(theme->motion, spec.motion)) {
        return animation::ToMotionSpec(*entry);
    }
    return animation::MotionSpec{};
}

animation::MotionSpec DeriveAxisFollowMotion(const animation::MotionSpec &engage_motion) noexcept
{
    double base_ms = 0.0;
    if (engage_motion.kind == animation::MotionKind::Spring &&
        engage_motion.spring.angular_frequency_rad_per_sec > 0.0) {
        base_ms =
            (2.0 * std::numbers::pi / engage_motion.spring.angular_frequency_rad_per_sec) * 1000.0;
    } else {
        base_ms = static_cast<double>(engage_motion.duration.duration_ns) / 1'000'000.0;
    }
    const double follow_ms = std::clamp(base_ms * 0.30, 35.0, 90.0);
    return animation::MotionSpec::FromSpring(animation::SpringSpec::FromResponse(follow_ms, 0.96));
}

double RaisedCosineWeight(double distance, double radius) noexcept
{
    if (radius <= 0.0 || distance >= radius) {
        return 0.0;
    }
    return 0.5 * (1.0 + std::cos(std::numbers::pi * distance / radius));
}

} // namespace

bool Scene::AnimationState::CollectMagnifyRestSlots(const Scene &scene, const Node &container,
                                                    bool row, std::vector<MagnifyRestSlot> &out,
                                                    double &rest_total)
{
    out.clear();
    rest_total = 0.0;
    const double gap = std::max(0.0, container.Content().style.spacing);

    for (const auto *child : scene.Children(container)) {
        if (!child || !scene.IsVisible(*child) || IsFloatingKind(child->Content().kind)) {
            continue;
        }
        const double authored = row ? child->Content().style.width : child->Content().style.height;
        const double measured =
            row ? child->layout.measured_size.width : child->layout.measured_size.height;
        const double rest_size = authored > 0.0 ? authored : measured;
        if (rest_size <= 0.0) {
            continue;
        }
        if (!out.empty()) {
            rest_total += gap;
        }
        const double start = rest_total;
        const double live_start = row ? child->layout.bounds.x : child->layout.bounds.y;
        const double live_size = row ? child->layout.bounds.width : child->layout.bounds.height;
        const bool magnifiable =
            child->Content().kind != Kind::Separator && rest_size > kMinMagnifiableRestPx;
        out.push_back(MagnifyRestSlot{child->id, magnifiable, start, rest_size,
                                      start + rest_size * 0.5, live_start,
                                      live_size > 0.0 ? live_size : rest_size});
        rest_total += rest_size;
    }
    return !out.empty() && rest_total > 0.0;
}

double Scene::AnimationState::MapPointerToRestAxis(double pointer_axis,
                                                   const std::vector<MagnifyRestSlot> &slots,
                                                   double rest_total, double spacing) noexcept
{
    if (slots.empty()) {
        return 0.0;
    }
    if (pointer_axis <= slots.front().live_start) {
        return 0.0;
    }
    const auto &last = slots.back();
    if (pointer_axis >= last.live_start + last.live_size) {
        return rest_total;
    }

    for (std::size_t i = 0; i < slots.size(); ++i) {
        const auto &slot = slots[i];
        const double live_end = slot.live_start + slot.live_size;
        if (pointer_axis <= live_end) {
            const double t =
                slot.live_size > 0.0
                    ? std::clamp((pointer_axis - slot.live_start) / slot.live_size, 0.0, 1.0)
                    : 0.5;
            return slot.rest_start + t * slot.rest_size;
        }
        if (i + 1U < slots.size()) {
            const double next_start = slots[i + 1U].live_start;
            if (pointer_axis < next_start) {
                const double live_gap = next_start - live_end;
                const double t = live_gap > 0.0
                                     ? std::clamp((pointer_axis - live_end) / live_gap, 0.0, 1.0)
                                     : 0.5;
                return slot.rest_start + slot.rest_size + t * spacing;
            }
        }
    }
    return rest_total;
}

contracts::LogicalRect Scene::AnimationState::ComputeMagnifyActivationBox(const Node &container,
                                                                          const MagnifySpec &spec,
                                                                          bool row,
                                                                          bool engaged) noexcept
{
    const auto &b = container.layout.bounds;
    const double cross = row ? b.height : b.width;
    const double extra_cross_neg =
        engaged ? (std::max(0.0, spec.lift) + cross * std::max(0.0, spec.scale - 1.0) +
                   kEngageEdgeMarginPx)
                : kEngageEdgeMarginPx;
    const double extra_cross_pos =
        engaged ? (std::max(0.0, -spec.lift) + kEngageEdgeMarginPx) : kEngageEdgeMarginPx;
    const double extra_main = engaged ? kEngageEdgeMarginPx : 0.0;

    if (row) {
        return {b.x - extra_main, b.y - extra_cross_neg, b.width + 2.0 * extra_main,
                b.height + extra_cross_neg + extra_cross_pos};
    }
    return {b.x - extra_cross_neg, b.y - extra_main, b.width + extra_cross_neg + extra_cross_pos,
            b.height + 2.0 * extra_main};
}

void Scene::AnimationState::BumpMagnifyEffectRevisions(
    Scene &scene, const std::unordered_map<std::uint32_t, ChildMagnifyEffect> &map)
{
    for (const auto &[idx, _] : map) {
        if (idx < scene.nodes_.size() && scene.nodes_[idx]) {
            if (Node *editable = scene.EditNode(scene.nodes_[idx]->id)) {
                ++editable->revision;
            }
        }
    }
}

bool Scene::AnimationState::RecomputeMagnifyWaveChildren(Scene &scene, MagnifyWave &wave,
                                                         const MagnifySpec &spec, bool row,
                                                         const std::vector<MagnifyRestSlot> &slots)
{
    const double e_layout = std::clamp(wave.presented_engagement, 0.0, kVisualEngageMax);
    const double e_visual =
        std::clamp(wave.presented_engagement, kVisualEngageMin, kVisualEngageMax);

    std::unordered_map<std::uint32_t, ChildMagnifyEffect> next_effects;
    next_effects.reserve(slots.size());

    if (std::abs(e_visual) > 1e-4 || e_layout > 1e-4) {
        for (const auto &slot : slots) {
            if (!slot.magnifiable) {
                continue;
            }
            const double weight =
                RaisedCosineWeight(std::abs(slot.rest_center - wave.presented_axis), spec.radius);
            if (weight <= 1e-4) {
                continue;
            }
            ChildMagnifyEffect eff;
            eff.layout_scale = std::max(1.0, 1.0 + (spec.scale - 1.0) * weight * e_layout);
            eff.visual_scale = std::max(0.92, 1.0 + (spec.scale - 1.0) * weight * e_visual);
            eff.lift = spec.lift * weight * e_visual;
            eff.row = row;
            if (eff.Active()) {
                next_effects.emplace(slot.id.index, eff);
            }
        }
    }

    bool changed = next_effects.size() != wave.child_effects.size();
    if (!changed) {
        for (const auto &[idx, eff] : next_effects) {
            const auto prev = wave.child_effects.find(idx);
            if (prev == wave.child_effects.end() || !prev->second.ApproximatelyEqual(eff)) {
                changed = true;
                break;
            }
        }
    }

    if (changed) {
        BumpMagnifyEffectRevisions(scene, wave.child_effects);
        BumpMagnifyEffectRevisions(scene, next_effects);
        wave.child_effects = std::move(next_effects);
    }

    return changed;
}

void Scene::AnimationState::RebuildChildMagnifyMap()
{
    child_magnify.clear();
    for (const auto &[key, wave] : magnify_waves) {
        (void)key;
        for (const auto &[child_idx, eff] : wave->child_effects) {
            child_magnify.insert_or_assign(child_idx, eff);
        }
    }
}

bool Scene::AnimationState::HasRunningMagnifyWaves() const noexcept
{
    for (const auto &[key, wave] : magnify_waves) {
        (void)key;
        if (wave->IsRunning()) {
            return true;
        }
    }
    return false;
}

void Scene::AnimationState::UpdateMagnifyDeadlines(std::uint64_t now,
                                                   std::uint64_t &next) const noexcept
{
    const auto fallback = scene_detail::AddSaturated(now, scene_detail::kFallbackSampleNs);
    for (const auto &[key, wave] : magnify_waves) {
        (void)key;
        if (wave->engagement.State() == animation::MotionState::Running) {
            const auto end = wave->engagement.CompletionDeadlineNs();
            next = std::min(next, end ? std::min(*end, fallback) : fallback);
        }
        if (wave->axis_pos.State() == animation::MotionState::Running) {
            const auto end = wave->axis_pos.CompletionDeadlineNs();
            next = std::min(next, end ? std::min(*end, fallback) : fallback);
        }
    }
}

void Scene::AnimationState::ApplyChildMagnify(const Node &node,
                                              SnapshotNode &snapshot) const noexcept
{
    snapshot.axis_magnify_scale = 1.0;
    const auto found = child_magnify.find(node.id.index);
    if (found == child_magnify.end()) {
        return;
    }

    const auto &eff = found->second;
    snapshot.axis_magnify_scale = eff.layout_scale;
    snapshot.presentation_scope_override = true;
    snapshot.presentation.scale_x *= eff.visual_scale;
    snapshot.presentation.scale_y *= eff.visual_scale;
    if (eff.row) {
        snapshot.presentation.origin_x = 0.5;
        snapshot.presentation.origin_y = 1.0;
        snapshot.presentation.translate_y -= eff.lift;
    } else {
        snapshot.presentation.origin_x = 1.0;
        snapshot.presentation.origin_y = 0.5;
        snapshot.presentation.translate_x -= eff.lift;
    }
}

bool Scene::AnimationState::SyncMagnifyPointers(Scene &scene, std::uint64_t now)
{
    if (scene.theme_ && contracts::IsReducedMotion(scene.theme_->motion)) {
        if (ClearMagnifyWaves(scene)) {
            scene.input_dirty_ = true;
            scene.Invalidate(Dirty::Layout | Dirty::Paint | Dirty::Composite);
            scene.RecordAnimationSample(now);
            return true;
        }
        return false;
    }

    bool any_changed = false;
    std::vector<MagnifyRestSlot> slots;

    for (const Node *container : scene.nodes_) {
        if (!container || !container->Content().descriptor->magnify.Active() ||
            !scene.IsVisible(*container)) {
            continue;
        }
        const auto &spec = container->Content().descriptor->magnify;
        const bool row = ui::MetaOf(container->Content().kind).layout_role == ui::LayoutRole::Row;
        const auto &bounds = container->layout.bounds;
        if (bounds.width <= 0.0 || bounds.height <= 0.0) {
            continue;
        }

        double rest_total = 0.0;
        if (!CollectMagnifyRestSlots(scene, *container, row, slots, rest_total)) {
            continue;
        }

        auto found = magnify_waves.find(container->id.index);
        if (found != magnify_waves.end() && found->second->container != container->id) {
            magnify_waves.erase(found);
            found = magnify_waves.end();
        }
        const bool was_engaged = found != magnify_waves.end() && found->second->engaged;
        const auto hit_box = ComputeMagnifyActivationBox(*container, spec, row, was_engaged);

        const InputState::Pointer *hit_pointer = nullptr;
        for (const auto &pointer : scene.input_state_->pointers) {
            if (pointer.inside && scene_detail::Inside(hit_box, pointer.position)) {
                hit_pointer = &pointer;
                break;
            }
        }

        const auto motion = ResolveMagnifyMotion(spec, scene.theme_);
        if (motion.IsInstant()) {
            continue;
        }

        if (hit_pointer) {
            if (found == magnify_waves.end()) {
                auto [it, _] = magnify_waves.emplace(
                    container->id.index, std::make_unique<MagnifyWave>(clock, container->id));
                found = it;
            }
            auto &wave = *found->second;
            const double pointer_axis = row ? hit_pointer->position.x : hit_pointer->position.y;
            const double mapped_axis = MapPointerToRestAxis(
                pointer_axis, slots, rest_total, std::max(0.0, container->Content().style.spacing));

            if (!wave.engaged) {
                wave.engaged = true;
                const double start_eng = wave.engagement.State() == animation::MotionState::Running
                                             ? wave.engagement.SampleAt(now).value
                                             : wave.presented_engagement;
                wave.presented_engagement = start_eng;
                if (wave.engagement.State() == animation::MotionState::Running) {
                    (void)wave.engagement.RetargetAt(1.0, motion, now);
                } else {
                    (void)wave.engagement.StartAt(start_eng, 1.0, 0.0, motion, now);
                }
                wave.presented_axis = mapped_axis;
                wave.target_axis = mapped_axis;
                wave.has_axis = true;
                wave.axis_pos.Cancel();
            } else if (!wave.has_axis) {
                wave.presented_axis = mapped_axis;
                wave.target_axis = mapped_axis;
                wave.has_axis = true;
            } else if (std::abs(mapped_axis - wave.target_axis) > kAxisRetargetEpsilon) {
                wave.target_axis = mapped_axis;
                const auto follow = DeriveAxisFollowMotion(motion);
                if (wave.axis_pos.State() == animation::MotionState::Running) {
                    (void)wave.axis_pos.RetargetAt(mapped_axis, follow, now);
                } else {
                    (void)wave.axis_pos.StartAt(wave.presented_axis, mapped_axis, 0.0, follow, now);
                }
            }

            if (RecomputeMagnifyWaveChildren(scene, wave, spec, row, slots)) {
                any_changed = true;
            }
            if (wave.IsRunning()) {
                any_changed = true;
            }
        } else if (found != magnify_waves.end() && found->second->engaged) {
            auto &wave = *found->second;
            wave.engaged = false;
            const double start_eng = wave.engagement.State() == animation::MotionState::Running
                                         ? wave.engagement.SampleAt(now).value
                                         : wave.presented_engagement;
            wave.presented_engagement = start_eng;
            if (wave.engagement.State() == animation::MotionState::Running) {
                (void)wave.engagement.RetargetAt(0.0, motion, now);
            } else {
                (void)wave.engagement.StartAt(start_eng, 0.0, 0.0, motion, now);
            }
            wave.axis_pos.Cancel();
            any_changed = true;
        }
    }

    if (any_changed) {
        RebuildChildMagnifyMap();
        scene.input_dirty_ = true;
        scene.Invalidate(Dirty::Layout | Dirty::Paint | Dirty::Composite);
        scene.RecordAnimationSample(now);
    }
    return any_changed;
}

bool Scene::AnimationState::AdvanceMagnifyWaves(Scene &scene, std::uint64_t now)
{
    if (magnify_waves.empty()) {
        return false;
    }

    bool any_changed = false;
    std::vector<MagnifyRestSlot> slots;

    for (auto it = magnify_waves.begin(); it != magnify_waves.end();) {
        auto &wave = *it->second;
        const Node *container = scene.Find(wave.container);
        if (!container || !scene.IsVisible(*container) ||
            !container->Content().descriptor->magnify.Active()) {
            BumpMagnifyEffectRevisions(scene, wave.child_effects);
            it = magnify_waves.erase(it);
            any_changed = true;
            continue;
        }

        if (wave.engagement.State() == animation::MotionState::Running) {
            const auto sample = wave.engagement.SampleAt(now);
            wave.presented_engagement =
                (sample.state == animation::MotionState::Finished || !std::isfinite(sample.value))
                    ? (wave.engaged ? 1.0 : 0.0)
                    : sample.value;
        }
        if (wave.axis_pos.State() == animation::MotionState::Running) {
            const auto sample = wave.axis_pos.SampleAt(now);
            wave.presented_axis =
                (sample.state == animation::MotionState::Finished || !std::isfinite(sample.value))
                    ? wave.target_axis
                    : sample.value;
        }

        const auto &spec = container->Content().descriptor->magnify;
        const bool row = ui::MetaOf(container->Content().kind).layout_role == ui::LayoutRole::Row;
        double rest_total = 0.0;
        if (CollectMagnifyRestSlots(scene, *container, row, slots, rest_total)) {
            if (RecomputeMagnifyWaveChildren(scene, wave, spec, row, slots)) {
                any_changed = true;
            }
        }

        if (!wave.engaged && !wave.IsRunning() && std::abs(wave.presented_engagement) <= 1e-4) {
            BumpMagnifyEffectRevisions(scene, wave.child_effects);
            it = magnify_waves.erase(it);
            any_changed = true;
        } else {
            ++it;
        }
    }

    if (any_changed) {
        RebuildChildMagnifyMap();
    }
    return any_changed;
}

bool Scene::AnimationState::ClearMagnifyWaves(Scene &scene) noexcept
{
    if (magnify_waves.empty() && child_magnify.empty()) {
        return false;
    }
    BumpMagnifyEffectRevisions(scene, child_magnify);
    magnify_waves.clear();
    child_magnify.clear();
    return true;
}

bool Scene::AnimationState::DropMagnifyNodes(Scene &scene,
                                             const std::vector<const Node *> &nodes) noexcept
{
    if (magnify_waves.empty()) {
        return false;
    }

    bool changed = false;
    for (const Node *node : nodes) {
        if (const auto it = magnify_waves.find(node->id.index);
            it != magnify_waves.end() && it->second->container == node->id) {
            BumpMagnifyEffectRevisions(scene, it->second->child_effects);
            magnify_waves.erase(it);
            changed = true;
        }
        if (child_magnify.erase(node->id.index) > 0U) {
            changed = true;
        }
    }
    if (changed) {
        RebuildChildMagnifyMap();
    }
    return changed;
}

} // namespace prism::runtime
