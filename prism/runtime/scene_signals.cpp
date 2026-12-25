#include "prism/animation/motion_adapter.hpp"
#include "prism/runtime/scene_snapshot.hpp"
#include "property_bindings_p.hpp"
#include "reactive_vm.hpp"
#include "scene_p.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

namespace prism::runtime {
namespace {

constexpr double kChannelRetargetEps = 1e-3;
constexpr double kOverrideCompareEps = 1e-4;
constexpr double kDefaultHysteresisPx = 4.0;

struct AxisChildRest {
    contracts::NodeId id;
    std::size_t index{0};
    double rest_start{0.0};
    double rest_size{0.0};
    double rest_cross{0.0};
    double rest_center{0.0};
    double live_start{0.0};
    double live_size{0.0};
};

animation::MotionSpec ResolveChannelMotion(const ReactiveChannelSpec &ch,
                                           const std::optional<contracts::ThemeSnapshot> &theme)
{
    if (!theme || contracts::IsReducedMotion(theme->motion) || ch.motion.empty()) {
        return animation::MotionSpec{};
    }
    const auto *entry = contracts::FindMotion(theme->motion, ch.motion);
    if (!entry) {
        return animation::MotionSpec{};
    }
    const auto base = animation::ToMotionSpec(*entry);
    if (base.IsInstant() || ch.follow_ratio <= 0.0) {
        return base;
    }

    double base_ms = 0.0;
    if (base.kind == animation::MotionKind::Spring &&
        base.spring.angular_frequency_rad_per_sec > 0.0) {
        base_ms = (2.0 * std::numbers::pi / base.spring.angular_frequency_rad_per_sec) * 1000.0;
    } else {
        base_ms = static_cast<double>(base.duration.duration_ns) / 1'000'000.0;
    }
    const double follow_ms = std::clamp(base_ms * ch.follow_ratio, 35.0, 90.0);
    const double damping = std::clamp(ch.follow_damping, 0.2, 2.0);
    return animation::MotionSpec::FromSpring(
        animation::SpringSpec::FromResponse(follow_ms, damping));
}

bool ContainerIsRow(Kind kind) noexcept
{
    return ui::MetaOf(kind).layout_role == ui::LayoutRole::Row;
}

double MapPointerToRest(double pointer_axis, const std::vector<AxisChildRest> &slots,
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

contracts::LogicalRect ComputeBehaviorActivationBox(const contracts::LogicalRect &bounds, bool row,
                                                    const ReactiveBehaviorSpec &spec,
                                                    bool engaged) noexcept
{
    const double pad_neg = engaged
                               ? (std::max(0.0, spec.engaged_pad_cross_neg) + kDefaultHysteresisPx)
                               : kDefaultHysteresisPx;
    const double pad_pos = engaged
                               ? (std::max(0.0, spec.engaged_pad_cross_pos) + kDefaultHysteresisPx)
                               : kDefaultHysteresisPx;
    const double pad_main = engaged ? std::max(kDefaultHysteresisPx, spec.engaged_pad_main) : 0.0;

    if (row) {
        return {bounds.x - pad_main, bounds.y - pad_neg, bounds.width + 2.0 * pad_main,
                bounds.height + pad_neg + pad_pos};
    }
    return {bounds.x - pad_neg, bounds.y - pad_main, bounds.width + pad_neg + pad_pos,
            bounds.height + 2.0 * pad_main};
}

} // namespace

bool Scene::AnimationState::ReactiveNodeOverride::SameAs(
    const ReactiveNodeOverride &other) const noexcept
{
    if (axis_layout_scale.has_value() != other.axis_layout_scale.has_value() ||
        prop_count != other.prop_count) {
        return false;
    }
    if (axis_layout_scale &&
        std::abs(*axis_layout_scale - *other.axis_layout_scale) > kOverrideCompareEps) {
        return false;
    }
    for (std::uint8_t i = 0; i < prop_count; ++i) {
        if (props[i].first != other.props[i].first ||
            std::abs(props[i].second - other.props[i].second) > kOverrideCompareEps) {
            return false;
        }
    }
    return true;
}

bool Scene::AnimationState::ReactiveNodeOverride::AffectsLayout() const noexcept
{
    if (axis_layout_scale && std::abs(*axis_layout_scale - 1.0) > kOverrideCompareEps) {
        return true;
    }
    for (std::uint8_t i = 0; i < prop_count; ++i) {
        if (Has(ui::MetaOf(props[i].first).dirty, Dirty::Layout)) {
            return true;
        }
    }
    return false;
}

void Scene::AnimationState::ReactiveNodeOverride::WriteProp(const ReactivePropTarget &target,
                                                            double raw_value) noexcept
{
    if (!std::isfinite(raw_value)) {
        return;
    }
    if (target.kind == ReactivePropKind::AxisLayoutScale) {
        const double clamped = std::clamp(raw_value, 0.25, 4.0);
        if (std::abs(clamped - 1.0) > kOverrideCompareEps) {
            axis_layout_scale = clamped;
        }
        return;
    }

    const double clamped = scene_detail::ClampScalarProperty(target.property, raw_value);
    for (std::uint8_t i = 0; i < prop_count; ++i) {
        if (props[i].first == target.property) {
            props[i].second = clamped;
            return;
        }
    }
    if (prop_count < kMaxProps) {
        props[prop_count++] = {target.property, clamped};
    }
}

void Scene::AnimationState::ReactiveNodeOverride::MergeFrom(
    const ReactiveNodeOverride &src) noexcept
{
    if (src.axis_layout_scale) {
        axis_layout_scale = axis_layout_scale ? (*axis_layout_scale * *src.axis_layout_scale)
                                              : *src.axis_layout_scale;
    }
    for (std::uint8_t i = 0; i < src.prop_count; ++i) {
        WriteProp({ReactivePropKind::DslProperty, src.props[i].first}, src.props[i].second);
    }
}

void Scene::AnimationState::BumpReactiveOverrideRevisions(
    Scene &scene, const std::unordered_map<std::uint32_t, ReactiveNodeOverride> &map)
{
    for (const auto &[idx, _] : map) {
        if (idx < scene.nodes_.size() && scene.nodes_[idx]) {
            if (Node *editable = scene.EditNode(scene.nodes_[idx]->id)) {
                ++editable->revision;
            }
        }
    }
}

SignalFrame Scene::AnimationState::BuildNodeSignalFrame(const Scene &scene, const Node &node,
                                                        const ReactiveBehaviorSpec *behavior_hint,
                                                        bool engaged_hint)
{
    SignalFrame frame;
    const auto &bounds = node.layout.bounds;
    const double rest_w = node.Content().style.width > 0.0 ? node.Content().style.width
                                                           : node.layout.measured_size.width;
    const double rest_h = node.Content().style.height > 0.0 ? node.Content().style.height
                                                            : node.layout.measured_size.height;
    const bool row = ContainerIsRow(node.Content().kind);

    frame.Set(SignalKind::RestX, bounds.x);
    frame.Set(SignalKind::RestY, bounds.y);
    frame.Set(SignalKind::RestWidth, rest_w);
    frame.Set(SignalKind::RestHeight, rest_h);
    frame.Set(SignalKind::RestMain, row ? rest_w : rest_h);
    frame.Set(SignalKind::RestCross, row ? rest_h : rest_w);
    frame.Set(SignalKind::RestCenterMain, (row ? rest_w : rest_h) * 0.5);
    frame.Set(SignalKind::RestCenterCross, (row ? rest_h : rest_w) * 0.5);

    frame.Set(SignalKind::LiveX, bounds.x);
    frame.Set(SignalKind::LiveY, bounds.y);
    frame.Set(SignalKind::LiveWidth, bounds.width);
    frame.Set(SignalKind::LiveHeight, bounds.height);

    const auto state = scene.State(node.id);
    frame.Set(SignalKind::Hovered, state.hovered ? 1.0 : 0.0);
    frame.Set(SignalKind::Pressed, state.pressed ? 1.0 : 0.0);

    const double scroll_off = node.layout.scroll_offset;
    const double scroll_max = std::max(0.0, node.layout.scroll_content_height - bounds.height);
    frame.Set(SignalKind::ScrollOffset, scroll_off);
    frame.Set(SignalKind::ScrollProgress, scroll_max > 0.0 ? scroll_off / scroll_max : 0.0);

    const double vw = scene.viewport_.width;
    const double vh = scene.viewport_.height;
    frame.Set(SignalKind::ViewportWidth, vw);
    frame.Set(SignalKind::ViewportHeight, vh);
    if (vw > 0.0) {
        const double cx = bounds.x + bounds.width * 0.5;
        frame.Set(SignalKind::ViewportProgressX, (cx / vw) * 2.0 - 1.0);
    }
    if (vh > 0.0) {
        const double cy = bounds.y + bounds.height * 0.5;
        frame.Set(SignalKind::ViewportProgressY, (cy / vh) * 2.0 - 1.0);
    }

    const contracts::LogicalRect hit_box =
        behavior_hint ? ComputeBehaviorActivationBox(bounds, row, *behavior_hint, engaged_hint)
                      : bounds;
    for (const auto &pointer : scene.input_state_->pointers) {
        if (!pointer.inside) {
            continue;
        }
        const bool inside = scene_detail::Inside(hit_box, pointer.position);
        if (inside) {
            frame.Set(SignalKind::PointerInside, 1.0);
            frame.Set(SignalKind::PointerLocalX, pointer.position.x - bounds.x);
            frame.Set(SignalKind::PointerLocalY, pointer.position.y - bounds.y);
            frame.Set(SignalKind::PointerPressed, pointer.captured ? 1.0 : 0.0);
            break;
        }
    }

    return frame;
}

void Scene::AnimationState::RebuildReactiveOverridesMap()
{
    reactive_overrides.clear();
    for (const auto &[key, rt] : reactive_behaviors) {
        (void)key;
        for (const auto &[node_idx, ov] : rt->node_overrides) {
            auto &dst = reactive_overrides[node_idx];
            dst.MergeFrom(ov);
        }
    }
}

bool Scene::AnimationState::HasRunningReactiveBehaviors() const noexcept
{
    for (const auto &[key, rt] : reactive_behaviors) {
        (void)key;
        if (rt->HasRunningChannels()) {
            return true;
        }
    }
    return false;
}

void Scene::AnimationState::UpdateReactiveDeadlines(std::uint64_t now,
                                                    std::uint64_t &next) const noexcept
{
    const auto fallback = scene_detail::AddSaturated(now, scene_detail::kFallbackSampleNs);
    for (const auto &[key, rt] : reactive_behaviors) {
        (void)key;
        for (const auto &ch : rt->channels) {
            if (ch.timeline.State() == animation::MotionState::Running) {
                const auto end = ch.timeline.CompletionDeadlineNs();
                next = std::min(next, end ? std::min(*end, fallback) : fallback);
            }
        }
    }
}

void Scene::AnimationState::ApplyReactiveOverrides(const Node &node,
                                                   SnapshotNode &snapshot) const noexcept
{
    const auto found = reactive_overrides.find(node.id.index);
    if (found == reactive_overrides.end()) {
        return;
    }

    const auto &ov = found->second;
    if (ov.axis_layout_scale) {
        snapshot.axis_magnify_scale *= *ov.axis_layout_scale;
    }
    for (std::uint8_t i = 0; i < ov.prop_count; ++i) {
        const DslProperty prop = ov.props[i].first;
        const double val = ov.props[i].second;
        if (ui::MetaOf(prop).Has(ui::PropFlags::VisualOnlyTransform)) {
            snapshot.presentation_scope_override = true;
            switch (prop) {
            case DslProperty::ScaleX:
                snapshot.presentation.scale_x *= val;
                break;
            case DslProperty::ScaleY:
                snapshot.presentation.scale_y *= val;
                break;
            case DslProperty::TranslateX:
                snapshot.presentation.translate_x += val;
                break;
            case DslProperty::TranslateY:
                snapshot.presentation.translate_y += val;
                break;
            case DslProperty::OriginX:
                snapshot.presentation.origin_x = val;
                break;
            case DslProperty::OriginY:
                snapshot.presentation.origin_y = val;
                break;
            case DslProperty::Opacity:
                snapshot.presentation.opacity *= std::clamp(val, 0.0, 1.0);
                break;
            default:
                break;
            }
        } else {
            PropertyBinder::ApplyToSnapshot(snapshot, prop, PropertyValue{val});
        }
    }
}

bool Scene::AnimationState::EvaluateReactiveBehaviorInstance(Scene &scene, const Node &owner,
                                                             const ReactiveBehaviorSpec &spec,
                                                             ReactiveBehaviorRuntime &rt,
                                                             std::uint64_t now, bool sync_targets,
                                                             bool &out_layout_changed)
{
    const bool row = ContainerIsRow(owner.Content().kind);
    const double gap = std::max(0.0, owner.Content().style.spacing);

    std::vector<AxisChildRest> child_slots;
    double rest_total = 0.0;
    std::size_t vis_idx = 0U;
    for (const auto *child : scene.Children(owner)) {
        if (!child || !scene.IsVisible(*child) || IsFloatingKind(child->Content().kind)) {
            continue;
        }
        const double authored_m =
            row ? child->Content().style.width : child->Content().style.height;
        const double measured_m =
            row ? child->layout.measured_size.width : child->layout.measured_size.height;
        const double rest_m = authored_m > 0.0 ? authored_m : measured_m;
        const double authored_c =
            row ? child->Content().style.height : child->Content().style.width;
        const double measured_c =
            row ? child->layout.measured_size.height : child->layout.measured_size.width;
        const double rest_c = authored_c > 0.0 ? authored_c : measured_c;
        if (rest_m <= 0.0) {
            continue;
        }
        if (!child_slots.empty()) {
            rest_total += gap;
        }
        const double start = rest_total;
        const double live_start = row ? child->layout.bounds.x : child->layout.bounds.y;
        const double live_size = row ? child->layout.bounds.width : child->layout.bounds.height;
        child_slots.push_back(AxisChildRest{child->id, vis_idx++, start, rest_m, rest_c,
                                            start + rest_m * 0.5, live_start,
                                            live_size > 0.0 ? live_size : rest_m});
        rest_total += rest_m;
    }

    SignalFrame self_frame = BuildNodeSignalFrame(scene, owner, &spec, rt.pointer_engaged);
    self_frame.Set(SignalKind::ContainerRestMain, rest_total);
    self_frame.Set(SignalKind::ChildCount, static_cast<double>(child_slots.size()));

    const bool inside_now = self_frame.Get(SignalKind::PointerInside) != 0.0;
    rt.pointer_engaged = inside_now;
    if (inside_now) {
        const double raw_ptr_main =
            owner.layout.bounds.x + self_frame.Get(SignalKind::PointerLocalX);
        const double raw_ptr_cross =
            owner.layout.bounds.y + self_frame.Get(SignalKind::PointerLocalY);
        const double mapped_main =
            !child_slots.empty()
                ? MapPointerToRest(row ? raw_ptr_main : raw_ptr_cross, child_slots, rest_total, gap)
                : (row ? self_frame.Get(SignalKind::PointerLocalX)
                       : self_frame.Get(SignalKind::PointerLocalY));
        const double mapped_cross = row ? self_frame.Get(SignalKind::PointerLocalY)
                                        : self_frame.Get(SignalKind::PointerLocalX);
        rt.last_rest_main = mapped_main;
        rt.last_rest_cross = mapped_cross;
        rt.has_last_rest = true;
        self_frame.Set(SignalKind::PointerRestMain, mapped_main);
        self_frame.Set(SignalKind::PointerRestCross, mapped_cross);
    } else if (rt.has_last_rest) {
        self_frame.Set(SignalKind::PointerRestMain, rt.last_rest_main);
        self_frame.Set(SignalKind::PointerRestCross, rt.last_rest_cross);
    }

    SignalFrame parent_frame;
    const SignalFrame *parent_ptr = nullptr;
    if (const Node *parent = scene.Parent(owner)) {
        parent_frame = BuildNodeSignalFrame(scene, *parent, nullptr, false);
        parent_ptr = &parent_frame;
    }

    std::array<SignalFrame, kMaxReactiveRefs> ref_frames{};
    const std::size_t ref_count = std::min(spec.ref_source_keys.size(), kMaxReactiveRefs);
    for (std::size_t r = 0; r < ref_count; ++r) {
        if (const auto it = scene.keyed_nodes_.find(spec.ref_source_keys[r]);
            it != scene.keyed_nodes_.end()) {
            if (const Node *ref_node = scene.Find(it->second)) {
                ref_frames[r] = BuildNodeSignalFrame(scene, *ref_node, nullptr, false);
            }
        }
    }

    std::array<double, kMaxReactiveChannels> channel_values{};
    const std::size_t ch_count = std::min(spec.channels.size(), kMaxReactiveChannels);
    if (rt.channels.size() < ch_count) {
        rt.channels.reserve(ch_count);
        while (rt.channels.size() < ch_count) {
            rt.channels.emplace_back(clock);
        }
    }

    bool any_channel_running = false;
    for (std::size_t i = 0; i < ch_count; ++i) {
        const auto &ch_spec = spec.channels[i];
        auto &ch_rt = rt.channels[i];
        const ReactiveEvalContext ctx{&self_frame,
                                      parent_ptr,
                                      nullptr,
                                      {ref_frames.data(), ref_count},
                                      {channel_values.data(), i},
                                      spec.params};

        if (sync_targets) {
            const double next_target = EvaluateReactiveExpr(ch_spec.target_expr, ctx);
            bool snap_rising = false;
            if (ch_spec.snap_on_rising_expr) {
                const bool high = EvaluateReactiveExpr(*ch_spec.snap_on_rising_expr, ctx) != 0.0;
                snap_rising = high && !ch_rt.prev_snap_high;
                ch_rt.prev_snap_high = high;
            }
            const auto motion = ResolveChannelMotion(ch_spec, scene.theme_);
            if (!ch_rt.initialized || snap_rising || motion.IsInstant()) {
                ch_rt.timeline.Cancel();
                ch_rt.presented = next_target;
                ch_rt.target = next_target;
                ch_rt.initialized = true;
            } else if (std::abs(next_target - ch_rt.target) > kChannelRetargetEps) {
                const double start_val = ch_rt.timeline.State() == animation::MotionState::Running
                                             ? ch_rt.timeline.SampleAt(now).value
                                             : ch_rt.presented;
                ch_rt.presented = std::isfinite(start_val) ? start_val : ch_rt.presented;
                ch_rt.target = next_target;
                if (ch_rt.timeline.State() == animation::MotionState::Running) {
                    (void)ch_rt.timeline.RetargetAt(next_target, motion, now);
                } else {
                    (void)ch_rt.timeline.StartAt(ch_rt.presented, next_target, 0.0, motion, now);
                }
            }
        }

        if (ch_rt.timeline.State() == animation::MotionState::Running) {
            const auto sample = ch_rt.timeline.SampleAt(now);
            ch_rt.presented =
                (sample.state == animation::MotionState::Finished || !std::isfinite(sample.value))
                    ? ch_rt.target
                    : sample.value;
        }
        if (ch_rt.timeline.State() == animation::MotionState::Running) {
            any_channel_running = true;
        }
        channel_values[i] = ch_rt.presented;
    }

    if (!spec.watches.empty()) {
        if (rt.prev_watch_states.size() != spec.watches.size()) {
            rt.prev_watch_states.assign(spec.watches.size(), false);
        }
        const ReactiveEvalContext watch_ctx{&self_frame,
                                            parent_ptr,
                                            nullptr,
                                            {ref_frames.data(), ref_count},
                                            {channel_values.data(), ch_count},
                                            spec.params};
        for (std::size_t wi = 0; wi < spec.watches.size(); ++wi) {
            const bool high =
                EvaluateReactiveExpr(spec.watches[wi].condition_expr, watch_ctx) != 0.0;
            if (high && !rt.prev_watch_states[wi] && !spec.watches[wi].action.Empty()) {
                pending_watch_events.push_back(spec.watches[wi].action);
            }
            rt.prev_watch_states[wi] = high;
        }
    }

    std::unordered_map<std::uint32_t, ReactiveNodeOverride> next_overrides;
    for (const auto &binding : spec.bindings) {
        if (binding.target_kind == ReactiveTargetKind::Self) {
            const ReactiveEvalContext ctx{&self_frame,
                                          parent_ptr,
                                          nullptr,
                                          {ref_frames.data(), ref_count},
                                          {channel_values.data(), ch_count},
                                          spec.params};
            if (binding.where_expr && EvaluateReactiveExpr(*binding.where_expr, ctx) == 0.0) {
                continue;
            }
            const double val = EvaluateReactiveExpr(binding.value_expr, ctx);
            next_overrides[owner.id.index].WriteProp(binding.target_prop, val);
        } else {
            for (const auto &slot : child_slots) {
                const Node *child = scene.Find(slot.id);
                if (!child) {
                    continue;
                }
                SignalFrame child_frame = BuildNodeSignalFrame(scene, *child, nullptr, false);
                child_frame.Set(SignalKind::RestMain, slot.rest_size);
                child_frame.Set(SignalKind::RestCross, slot.rest_cross);
                child_frame.Set(SignalKind::RestCenterMain, slot.rest_center);
                child_frame.Set(SignalKind::ContainerRestMain, rest_total);
                child_frame.Set(SignalKind::ChildIndex, static_cast<double>(slot.index));
                child_frame.Set(SignalKind::ChildCount, static_cast<double>(child_slots.size()));

                const ReactiveEvalContext ctx{&self_frame,
                                              parent_ptr,
                                              &child_frame,
                                              {ref_frames.data(), ref_count},
                                              {channel_values.data(), ch_count},
                                              spec.params};
                if (binding.where_expr && EvaluateReactiveExpr(*binding.where_expr, ctx) == 0.0) {
                    continue;
                }
                const double val = EvaluateReactiveExpr(binding.value_expr, ctx);
                next_overrides[slot.id.index].WriteProp(binding.target_prop, val);
            }
        }
    }

    // Remove empty overrides so idle nodes keep zero entries.
    std::erase_if(next_overrides, [](const auto &entry) {
        return !entry.second.axis_layout_scale && entry.second.prop_count == 0U;
    });

    bool changed = next_overrides.size() != rt.node_overrides.size();
    if (!changed) {
        for (const auto &[idx, ov] : next_overrides) {
            const auto prev = rt.node_overrides.find(idx);
            if (prev == rt.node_overrides.end() || !prev->second.SameAs(ov)) {
                changed = true;
                break;
            }
        }
    }

    if (changed) {
        for (const auto &[idx, ov] : rt.node_overrides) {
            (void)idx;
            if (ov.AffectsLayout()) {
                out_layout_changed = true;
            }
        }
        for (const auto &[idx, ov] : next_overrides) {
            (void)idx;
            if (ov.AffectsLayout()) {
                out_layout_changed = true;
            }
        }
        BumpReactiveOverrideRevisions(scene, rt.node_overrides);
        BumpReactiveOverrideRevisions(scene, next_overrides);
        rt.node_overrides = std::move(next_overrides);
    }

    return changed || (sync_targets && any_channel_running);
}

bool Scene::AnimationState::SyncReactiveBehaviors(Scene &scene, std::uint64_t now)
{
    bool any_changed = false;
    bool layout_changed = false;

    for (const Node *node : scene.nodes_) {
        if (!node || !scene.IsVisible(*node) || node->Content().descriptor->behaviors.empty()) {
            continue;
        }
        const auto &behaviors = node->Content().descriptor->behaviors;
        for (std::size_t bi = 0; bi < behaviors.size(); ++bi) {
            if (!behaviors[bi].Active()) {
                continue;
            }
            const ReactiveKey key{node->id.index, static_cast<std::uint32_t>(bi)};
            auto it = reactive_behaviors.find(key);
            if (it != reactive_behaviors.end() && it->second->owner != node->id) {
                BumpReactiveOverrideRevisions(scene, it->second->node_overrides);
                reactive_behaviors.erase(it);
                it = reactive_behaviors.end();
                any_changed = true;
                layout_changed = true;
            }
            if (it == reactive_behaviors.end()) {
                auto [inserted, _] = reactive_behaviors.emplace(
                    key, std::make_unique<ReactiveBehaviorRuntime>(clock, node->id, bi,
                                                                   behaviors[bi].channels.size()));
                it = inserted;
            }
            if (EvaluateReactiveBehaviorInstance(scene, *node, behaviors[bi], *it->second, now,
                                                 true, layout_changed)) {
                any_changed = true;
            }
        }
    }

    if (any_changed) {
        RebuildReactiveOverridesMap();
        if (layout_changed) {
            scene.input_dirty_ = true;
            scene.Invalidate(Dirty::Layout | Dirty::Paint | Dirty::Composite);
        } else {
            scene.Invalidate(Dirty::Paint);
        }
        scene.RecordAnimationSample(now);
    }
    return any_changed;
}

bool Scene::AnimationState::AdvanceReactiveBehaviors(Scene &scene, std::uint64_t now,
                                                     bool &out_layout_changed)
{
    if (reactive_behaviors.empty()) {
        return false;
    }

    bool any_changed = false;
    for (auto it = reactive_behaviors.begin(); it != reactive_behaviors.end();) {
        auto &rt = *it->second;
        const Node *owner = scene.Find(rt.owner);
        if (!owner || !scene.IsVisible(*owner) ||
            rt.behavior_index >= owner->Content().descriptor->behaviors.size()) {
            BumpReactiveOverrideRevisions(scene, rt.node_overrides);
            out_layout_changed = true;
            it = reactive_behaviors.erase(it);
            any_changed = true;
            continue;
        }
        if (rt.HasRunningChannels()) {
            const auto &spec = owner->Content().descriptor->behaviors[rt.behavior_index];
            if (EvaluateReactiveBehaviorInstance(scene, *owner, spec, rt, now, false,
                                                 out_layout_changed)) {
                any_changed = true;
            }
        }
        ++it;
    }

    if (any_changed) {
        RebuildReactiveOverridesMap();
    }
    return any_changed;
}

bool Scene::AnimationState::ClearReactiveBehaviors(Scene &scene) noexcept
{
    pending_watch_events.clear();
    if (reactive_behaviors.empty() && reactive_overrides.empty()) {
        return false;
    }
    BumpReactiveOverrideRevisions(scene, reactive_overrides);
    reactive_behaviors.clear();
    reactive_overrides.clear();
    return true;
}

bool Scene::AnimationState::AdoptReactiveBehaviorsFrom(Scene &scene, const Node &next_node,
                                                       const Node &prev_node,
                                                       AnimationState &prev_anim, std::uint64_t now,
                                                       bool &out_layout_changed)
{
    const auto &next_behaviors = next_node.Content().descriptor->behaviors;
    const auto &prev_behaviors = prev_node.Content().descriptor->behaviors;
    if (next_behaviors.empty() || prev_behaviors.empty()) {
        return false;
    }

    bool adopted = false;
    for (std::size_t bi = 0; bi < next_behaviors.size() && bi < prev_behaviors.size(); ++bi) {
        if (next_behaviors[bi].name != prev_behaviors[bi].name ||
            next_behaviors[bi].channels.size() != prev_behaviors[bi].channels.size()) {
            continue;
        }
        const ReactiveKey prev_key{prev_node.id.index, static_cast<std::uint32_t>(bi)};
        const auto pit = prev_anim.reactive_behaviors.find(prev_key);
        if (pit == prev_anim.reactive_behaviors.end() || pit->second->owner != prev_node.id) {
            continue;
        }

        auto rt = std::move(pit->second);
        prev_anim.reactive_behaviors.erase(pit);
        rt->owner = next_node.id;
        rt->behavior_index = bi;
        rt->node_overrides.clear();
        if (rt->prev_watch_states.size() != next_behaviors[bi].watches.size()) {
            rt->prev_watch_states.resize(next_behaviors[bi].watches.size(), false);
        }

        const ReactiveKey next_key{next_node.id.index, static_cast<std::uint32_t>(bi)};
        auto [it, _] = reactive_behaviors.insert_or_assign(next_key, std::move(rt));
        (void)EvaluateReactiveBehaviorInstance(scene, next_node, next_behaviors[bi], *it->second,
                                               now, false, out_layout_changed);
        adopted = true;
    }
    return adopted;
}

void Scene::AnimationState::DrainWatchEvents(std::vector<EventBinding> &out) noexcept
{
    if (pending_watch_events.empty()) {
        return;
    }
    if (out.empty()) {
        out = std::move(pending_watch_events);
    } else {
        out.insert(out.end(), std::make_move_iterator(pending_watch_events.begin()),
                   std::make_move_iterator(pending_watch_events.end()));
    }
    pending_watch_events.clear();
}

std::vector<EventBinding> Scene::TakeWatchEvents()
{
    std::vector<EventBinding> out;
    if (animation_state_) {
        animation_state_->DrainWatchEvents(out);
    }
    return out;
}

bool Scene::AnimationState::DropReactiveNodes(Scene &scene,
                                              const std::vector<const Node *> &nodes) noexcept
{
    if (reactive_behaviors.empty()) {
        return false;
    }

    bool changed = false;
    for (const Node *node : nodes) {
        for (auto it = reactive_behaviors.begin(); it != reactive_behaviors.end();) {
            if (it->second->owner == node->id) {
                BumpReactiveOverrideRevisions(scene, it->second->node_overrides);
                it = reactive_behaviors.erase(it);
                changed = true;
            } else {
                ++it;
            }
        }
        if (reactive_overrides.erase(node->id.index) > 0U) {
            changed = true;
        }
    }
    if (changed) {
        RebuildReactiveOverridesMap();
    }
    return changed;
}

} // namespace prism::runtime
