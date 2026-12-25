#include "prism/animation/motion_adapter.hpp"
#include "prism/runtime/display_list_builder.hpp"
#include "prism/runtime/scene_snapshot.hpp"
#include "scene_p.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

namespace prism::runtime {
namespace {

constexpr std::size_t kMaxExitGhosts = 24;
constexpr std::size_t kMaxTextTransitions = 32;
constexpr std::size_t kMaxTextTransitionBytes = 32;

animation::MotionSpec
ResolveTransitionSpecMotion(const TransitionSpec &spec,
                            const std::optional<contracts::ThemeSnapshot> &theme)
{
    if (theme && contracts::IsReducedMotion(theme->motion)) {
        return animation::MotionSpec{};
    }
    if (!spec.motion.empty() && theme) {
        if (const auto *entry = contracts::FindMotion(theme->motion, spec.motion)) {
            return animation::ToMotionSpec(*entry);
        }
    }
    if (spec.duration_ms > 0) {
        return animation::MotionSpec::FromDuration(
            {static_cast<std::uint64_t>(spec.duration_ms) * 1'000'000ULL, 0, spec.easing, {}});
    }
    return animation::MotionSpec{};
}

animation::MotionSpec ResolvePoseMotion(const LifecyclePose &pose,
                                        const std::vector<TransitionSpec> &transitions,
                                        DslProperty property,
                                        const std::optional<contracts::ThemeSnapshot> &theme)
{
    if (theme && contracts::IsReducedMotion(theme->motion)) {
        return animation::MotionSpec{};
    }
    if (!pose.motion.empty() && theme) {
        if (const auto *entry = contracts::FindMotion(theme->motion, pose.motion)) {
            return animation::ToMotionSpec(*entry);
        }
    }
    if (const auto *spec = scene_detail::FindTransitionSpec(transitions, property)) {
        return ResolveTransitionSpecMotion(*spec, theme);
    }
    return animation::MotionSpec{};
}

double PresentationPropValue(const VisualPresentation &p, DslProperty prop) noexcept
{
    switch (prop) {
    case DslProperty::Opacity:
        return p.opacity;
    case DslProperty::TranslateX:
        return p.translate_x;
    case DslProperty::TranslateY:
        return p.translate_y;
    case DslProperty::ScaleX:
        return p.scale_x;
    case DslProperty::ScaleY:
        return p.scale_y;
    default:
        return 0.0;
    }
}

void AssignPresentationProp(VisualPresentation &p, DslProperty prop, double value) noexcept
{
    switch (prop) {
    case DslProperty::Opacity:
        p.opacity = std::clamp(value, 0.0, 1.0);
        break;
    case DslProperty::TranslateX:
        p.translate_x = value;
        break;
    case DslProperty::TranslateY:
        p.translate_y = value;
        break;
    case DslProperty::ScaleX:
        p.scale_x = std::clamp(value, 0.01, 4.0);
        break;
    case DslProperty::ScaleY:
        p.scale_y = std::clamp(value, 0.01, 4.0);
        break;
    default:
        break;
    }
}

} // namespace

std::uint64_t Scene::AnimationState::CombineLifecycleKey(std::uint64_t source_key,
                                                         std::uint64_t remount_key) noexcept
{
    if (source_key == 0U || remount_key == 0U) {
        return source_key;
    }
    std::uint64_t h = source_key ^ (remount_key + 0x9E3779B97F4A7C15ULL + (source_key << 6U) +
                                    (source_key >> 2U));
    return h == 0U ? 1ULL : h;
}

std::uint64_t Scene::AnimationState::LifecycleIdentity(const Node &node) noexcept
{
    return CombineLifecycleKey(node.Content().descriptor->source_key, node.runtime.remount_key);
}

Scene::AnimationState::LiveScalarSample
Scene::AnimationState::SampleNodeScalar(const Node &node, const AnimationState *anim,
                                        DslProperty prop, std::uint64_t now)
{
    LiveScalarSample result;
    result.value = PresentationPropValue(node.Content().presentation, prop);
    if (!anim) {
        return result;
    }
    const auto it = anim->tracks.find({node.id.index, prop});
    if (it == anim->tracks.end() || it->second->node != node.id) {
        return result;
    }
    const auto sample = it->second->progress.SampleAt(now);
    const auto visual = it->second->Evaluate(sample);
    if (const auto *num = std::get_if<double>(&visual)) {
        result.value = *num;
        result.velocity = std::isfinite(sample.velocity) ? sample.velocity : 0.0;
        result.has_track = true;
    }
    return result;
}

bool Scene::AnimationState::HasExitingAncestor(
    const Scene &source, const Node &node,
    const std::unordered_map<std::uint64_t, Node *> *surviving_keys,
    const std::vector<const Node *> *removed_set)
{
    for (const Node *anc = source.Parent(node); anc; anc = source.Parent(*anc)) {
        if (anc->Content().descriptor->exit_pose.Empty()) {
            continue;
        }
        if (surviving_keys) {
            const std::uint64_t akey = LifecycleIdentity(*anc);
            if (akey != 0U && !surviving_keys->contains(akey)) {
                return true;
            }
        }
        if (removed_set &&
            std::find(removed_set->begin(), removed_set->end(), anc) != removed_set->end()) {
            return true;
        }
    }
    return false;
}

bool Scene::AnimationState::ExitGhost::Channel::Start(double from, double dst,
                                                      double initial_velocity,
                                                      const animation::MotionSpec &motion,
                                                      std::uint64_t now)
{
    if (motion.IsInstant() ||
        (std::abs(from - dst) <= 1e-6 && std::abs(initial_velocity) <= 1e-6)) {
        return false;
    }
    value = from;
    velocity = initial_velocity;
    target = dst;
    active = timeline.StartAt(from, dst, initial_velocity, motion, now);
    return active;
}

bool Scene::AnimationState::ExitGhost::Channel::Advance(std::uint64_t now, bool &any_running)
{
    if (!active) {
        return false;
    }
    const auto sample = timeline.SampleAt(now);
    const double next =
        (sample.state == animation::MotionState::Finished || !std::isfinite(sample.value))
            ? target
            : scene_detail::ClampScalarProperty(property, sample.value);
    const bool changed = std::abs(next - value) > 1e-6;
    value = next;
    velocity = std::isfinite(sample.velocity) ? sample.velocity : 0.0;
    if (sample.state == animation::MotionState::Finished ||
        sample.state == animation::MotionState::Cancelled) {
        active = false;
        velocity = 0.0;
    } else {
        any_running = true;
    }
    return changed;
}

void Scene::AnimationState::ExitGhost::Channel::UpdateDeadline(std::uint64_t now,
                                                               std::uint64_t &next) const
{
    if (!active) {
        return;
    }
    const auto end = timeline.CompletionDeadlineNs();
    const auto fallback = scene_detail::AddSaturated(now, scene_detail::kFallbackSampleNs);
    const auto candidate = end ? std::min(*end, fallback) : fallback;
    next = std::min(next, candidate);
}

bool Scene::AnimationState::ExitGhost::Advance(std::uint64_t now, bool &changed)
{
    bool any_running = false;
    for (auto &ch : channels) {
        if (ch->Advance(now, any_running)) {
            AssignPresentationProp(current, ch->property, ch->value);
            changed = true;
        }
    }
    return any_running;
}

void Scene::AnimationState::ExitGhost::UpdateDeadline(std::uint64_t now, std::uint64_t &next) const
{
    for (const auto &ch : channels) {
        ch->UpdateDeadline(now, next);
    }
}

const Scene::AnimationState::ExitGhost::Channel *
Scene::AnimationState::ExitGhost::FindChannel(DslProperty prop) const noexcept
{
    for (const auto &ch : channels) {
        if (ch->property == prop) {
            return ch.get();
        }
    }
    return nullptr;
}

void Scene::AnimationState::StartSingleEnterTrack(
    const std::optional<contracts::ThemeSnapshot> &theme, Node &node, const LifecyclePose &enter,
    DslProperty prop, double from_val, double initial_velocity, double target_val,
    std::uint64_t now)
{
    if (std::abs(from_val - target_val) <= 1e-6 && std::abs(initial_velocity) <= 1e-6) {
        return;
    }
    const auto motion =
        ResolvePoseMotion(enter, node.Content().descriptor->transitions, prop, theme);
    if (motion.IsInstant()) {
        return;
    }
    auto track = std::make_unique<Track>(clock, node.id, prop, PropertyValue{from_val},
                                         PropertyValue{target_val});
    if (track->progress.StartAt(from_val, target_val, initial_velocity, motion, now)) {
        tracks.insert_or_assign({node.id.index, prop}, std::move(track));
        ++node.revision;
    }
}

bool Scene::AnimationState::StartEnterTracksForNode(
    const std::optional<contracts::ThemeSnapshot> &theme, Node &node, const ExitGhost *interrupted,
    std::uint64_t now)
{
    const auto &enter = node.Content().descriptor->enter_pose;
    if (enter.Empty()) {
        return false;
    }
    const std::size_t before = tracks.size();
    for (const auto &assign : enter.properties) {
        const auto *enter_num = std::get_if<double>(&assign.value);
        if (!enter_num) {
            continue;
        }
        const double target_val = PresentationPropValue(node.Content().presentation, assign.id);
        double from_val = *enter_num;
        double velocity = 0.0;
        if (interrupted) {
            from_val = PresentationPropValue(interrupted->current, assign.id);
            if (const auto *ch = interrupted->FindChannel(assign.id)) {
                velocity = ch->velocity;
            }
        }
        StartSingleEnterTrack(theme, node, enter, assign.id, from_val, velocity, target_val, now);
    }
    return tracks.size() != before;
}

std::unique_ptr<Scene::AnimationState::ExitGhost> Scene::AnimationState::CreateExitGhost(
    const Node &node, const AnimationState *source_anim, const animation::AnimationClock &clock,
    const std::optional<contracts::ThemeSnapshot> &theme, std::uint64_t source_key,
    const RenderTree &render_tree, contracts::ResourceId font, std::uint64_t now)
{
    const auto &exit = node.Content().descriptor->exit_pose;
    if (exit.Empty()) {
        return nullptr;
    }

    std::vector<contracts::ResourceId> image_ids;
    auto captured =
        DisplayListBuilder::CaptureSubtreeContent(render_tree, node.id, font, &image_ids);
    if (!captured || captured->commands.empty()) {
        return nullptr;
    }

    auto ghost = std::make_unique<ExitGhost>();
    ghost->source_key = source_key;
    ghost->paint = std::move(*captured);
    ghost->current = node.Content().presentation;
    ghost->image_ids = std::move(image_ids);

    const auto &transitions = node.Content().descriptor->transitions;
    for (const auto &assign : exit.properties) {
        const auto *target_num = std::get_if<double>(&assign.value);
        if (!target_num) {
            continue;
        }
        const auto live = SampleNodeScalar(node, source_anim, assign.id, now);
        AssignPresentationProp(ghost->current, assign.id, live.value);
        const auto motion = ResolvePoseMotion(exit, transitions, assign.id, theme);
        auto ch = std::make_unique<ExitGhost::Channel>(clock, assign.id, live.value);
        if (ch->Start(live.value, *target_num, live.velocity, motion, now)) {
            ghost->channels.push_back(std::move(ch));
        }
    }
    if (ghost->channels.empty()) {
        return nullptr;
    }
    return ghost;
}

bool Scene::AnimationState::CaptureRemountExitGhost(const Scene &scene, const Node &node,
                                                    std::uint64_t old_lifecycle_key,
                                                    std::uint64_t now)
{
    if (!scene.render_tree_ || !scene.IsVisible(node) || exit_ghosts.size() >= kMaxExitGhosts ||
        (scene.theme_ && contracts::IsReducedMotion(scene.theme_->motion))) {
        return false;
    }
    if (auto ghost = CreateExitGhost(node, this, clock, scene.theme_, old_lifecycle_key,
                                     *scene.render_tree_, scene.font_, now)) {
        exit_ghosts.push_back(std::move(ghost));
        return true;
    }
    return false;
}

bool Scene::AnimationState::SpawnRemountEnterTracks(
    const std::optional<contracts::ThemeSnapshot> &theme, Node &node,
    std::uint64_t new_lifecycle_key, std::uint64_t now)
{
    if (theme && contracts::IsReducedMotion(theme->motion)) {
        return false;
    }
    std::unique_ptr<ExitGhost> interrupted;
    if (new_lifecycle_key != 0U) {
        const auto found = std::find_if(
            exit_ghosts.begin(), exit_ghosts.end(),
            [new_lifecycle_key](const auto &g) { return g && g->source_key == new_lifecycle_key; });
        if (found != exit_ghosts.end()) {
            interrupted = std::move(*found);
            exit_ghosts.erase(found);
        }
    }
    return StartEnterTracksForNode(theme, node, interrupted.get(), now);
}

bool Scene::AnimationState::StartTextTransition(
    const std::optional<contracts::ThemeSnapshot> &theme, Node &node, std::string old_text,
    std::shared_ptr<const ShapedText> old_shaped, bool shape_was_dirty, std::uint64_t now)
{
    const auto &content = node.Content();
    const auto mode = content.style.text_motion;
    const std::string &new_text = content.text;
    const auto existing = text_transitions.find(node.id.index);

    if (content.kind != Kind::Text || mode == contracts::TextMotion::None ||
        content.style.text_wrap != contracts::TextWrap::None ||
        (theme && contracts::IsReducedMotion(theme->motion)) || old_text.empty() ||
        new_text.empty() || old_text == new_text || old_text.size() > kMaxTextTransitionBytes ||
        new_text.size() > kMaxTextTransitionBytes) {
        if (existing != text_transitions.end()) {
            text_transitions.erase(existing);
        }
        return false;
    }

    const auto *spec =
        scene_detail::FindTransitionSpec(content.descriptor->transitions, DslProperty::Text);
    if (!spec) {
        if (existing != text_transitions.end()) {
            text_transitions.erase(existing);
        }
        return false;
    }
    const auto motion = ResolveTransitionSpecMotion(*spec, theme);
    if (motion.IsInstant()) {
        if (existing != text_transitions.end()) {
            text_transitions.erase(existing);
        }
        return false;
    }

    if (shape_was_dirty) {
        if (existing != text_transitions.end() && existing->second->node == node.id &&
            existing->second->data && existing->second->data->old_shaped &&
            !existing->second->data->old_shaped->Empty()) {
            old_text = existing->second->data->old_text;
            old_shaped = existing->second->data->old_shaped;
        } else {
            if (existing != text_transitions.end()) {
                text_transitions.erase(existing);
            }
            return false;
        }
    }
    if (!old_shaped || old_shaped->Empty() || old_text == new_text) {
        if (existing != text_transitions.end()) {
            text_transitions.erase(existing);
        }
        return false;
    }

    if (existing == text_transitions.end() && text_transitions.size() >= kMaxTextTransitions) {
        return false;
    }

    auto payload = std::make_shared<TextTransitionData>(
        TextTransitionData{mode, std::move(old_text), new_text, std::move(old_shaped)});
    auto tr = std::make_unique<TextTransition>(clock, node.id, std::move(payload));
    if (!tr->progress.StartAt(0.0, 1.0, 0.0, motion, now)) {
        if (existing != text_transitions.end()) {
            text_transitions.erase(existing);
        }
        return false;
    }

    text_transitions.insert_or_assign(node.id.index, std::move(tr));
    return true;
}

namespace {

std::uint64_t DisambiguateKey(std::uint64_t base_key,
                              std::unordered_map<std::uint64_t, std::uint32_t> &occurrences)
{
    const std::uint32_t ordinal = occurrences[base_key]++;
    if (ordinal == 0U) {
        return base_key;
    }
    std::uint64_t h = base_key ^ (static_cast<std::uint64_t>(ordinal) * 0x9E3779B97F4A7C15ULL);
    return h == 0U ? 1ULL : h;
}

} // namespace

void Scene::AdoptTransitionsFrom(Scene &previous)
{
    if (!animation_state_ || (theme_ && contracts::IsReducedMotion(theme_->motion))) {
        return;
    }

    const bool has_prev_ghosts =
        previous.animation_state_ && (!previous.animation_state_->exit_ghosts.empty() ||
                                      !previous.animation_state_->text_transitions.empty() ||
                                      !previous.animation_state_->reactive_behaviors.empty());
    if (!has_motion_nodes_ && !previous.has_motion_nodes_ && !has_prev_ghosts) {
        return;
    }

    const auto now = animation_state_->clock.NowNs();
    std::unordered_map<std::uint64_t, const Node *> prev_nodes;
    std::unordered_map<std::uint64_t, std::uint32_t> prev_occ;
    for (const Node *node : previous.nodes_) {
        if (!node || !previous.IsVisible(*node)) {
            continue;
        }
        const std::uint64_t raw_key = AnimationState::LifecycleIdentity(*node);
        if (raw_key != 0U) {
            prev_nodes.emplace(DisambiguateKey(raw_key, prev_occ), node);
        }
    }

    std::unordered_map<std::uint64_t, std::unique_ptr<AnimationState::ExitGhost>> prev_ghosts;
    if (previous.animation_state_) {
        for (auto &ghost : previous.animation_state_->exit_ghosts) {
            if (ghost && ghost->source_key != 0U) {
                prev_ghosts.emplace(ghost->source_key, std::move(ghost));
            }
        }
        previous.animation_state_->exit_ghosts.clear();
    }

    std::unordered_map<std::uint64_t, Node *> next_nodes;
    std::unordered_map<std::uint64_t, std::uint32_t> next_occ;
    for (const Node *raw : nodes_) {
        if (!raw || !IsVisible(*raw)) {
            continue;
        }
        const std::uint64_t raw_key = AnimationState::LifecycleIdentity(*raw);
        if (raw_key != 0U) {
            if (Node *editable = EditNode(raw->id)) {
                next_nodes.emplace(DisambiguateKey(raw_key, next_occ), editable);
            }
        }
    }

    bool any_started = false;
    bool reactive_adopted = false;
    bool reactive_layout_changed = false;
    for (const auto &[key, node] : next_nodes) {
        if (const auto prev_it = prev_nodes.find(key); prev_it != prev_nodes.end()) {
            const Node *prev_node = prev_it->second;
            if (previous.animation_state_ && !node->Content().descriptor->behaviors.empty()) {
                if (animation_state_->AdoptReactiveBehaviorsFrom(*this, *node, *prev_node,
                                                                 *previous.animation_state_, now,
                                                                 reactive_layout_changed)) {
                    reactive_adopted = true;
                    any_started = true;
                }
            }
            for (const auto &spec : node->Content().descriptor->transitions) {
                if (IsStateProperty(*node, spec.property)) {
                    continue;
                }
                if (spec.property == DslProperty::Text) {
                    if (node->Content().kind == Kind::Text &&
                        node->Content().style.text_motion != contracts::TextMotion::None) {
                        std::unique_ptr<AnimationState::TextTransition> prev_tr;
                        if (previous.animation_state_) {
                            if (const auto tit = previous.animation_state_->text_transitions.find(
                                    prev_node->id.index);
                                tit != previous.animation_state_->text_transitions.end() &&
                                tit->second->node == prev_node->id) {
                                prev_tr = std::move(tit->second);
                                previous.animation_state_->text_transitions.erase(tit);
                            }
                        }

                        if (prev_node->Content().text != node->Content().text) {
                            std::string old_text = prev_node->Content().text;
                            std::shared_ptr<const ShapedText> old_shaped =
                                prev_node->layout.ShareShape();
                            bool dirty = prev_node->layout.ShapeDirty();
                            if (dirty && prev_tr && prev_tr->data && prev_tr->data->old_shaped &&
                                !prev_tr->data->old_shaped->Empty()) {
                                old_text = prev_tr->data->old_text;
                                old_shaped = prev_tr->data->old_shaped;
                                dirty = false;
                            }
                            if (animation_state_->StartTextTransition(
                                    theme_, *node, std::move(old_text), std::move(old_shaped),
                                    dirty, now)) {
                                ++node->revision;
                                any_started = true;
                            }
                        } else if (prev_tr && animation_state_->text_transitions.size() <
                                                  kMaxTextTransitions) {
                            prev_tr->node = node->id;
                            animation_state_->text_transitions.insert_or_assign(node->id.index,
                                                                                std::move(prev_tr));
                            ++node->revision;
                            any_started = true;
                        }
                    }
                    continue;
                }
                PropertyValue old_val = previous.CurrentProperty(*prev_node, spec.property);
                bool had_track = false;
                if (previous.animation_state_) {
                    const auto t_it = previous.animation_state_->tracks.find(
                        {prev_node->id.index, spec.property});
                    if (t_it != previous.animation_state_->tracks.end() &&
                        t_it->second->node == prev_node->id) {
                        old_val = t_it->second->Evaluate(t_it->second->progress.SampleAt(now));
                        had_track = true;
                    }
                }
                const auto target = CurrentProperty(*node, spec.property);
                if (had_track || old_val != target) {
                    any_started |= RetargetPresentation(*node, spec.property, old_val, target, now);
                }
            }
            continue;
        }

        const AnimationState::ExitGhost *interrupted = nullptr;
        const auto ghost_it = prev_ghosts.find(key);
        if (ghost_it != prev_ghosts.end()) {
            interrupted = ghost_it->second.get();
        }
        any_started |= animation_state_->StartEnterTracksForNode(theme_, *node, interrupted, now);
        if (ghost_it != prev_ghosts.end()) {
            prev_ghosts.erase(ghost_it);
        }
    }

    for (auto &[key, ghost] : prev_ghosts) {
        if (!next_nodes.contains(key) && animation_state_->exit_ghosts.size() < kMaxExitGhosts) {
            animation_state_->exit_ghosts.push_back(std::move(ghost));
        }
    }

    if (previous.render_tree_) {
        for (const auto &[key, prev_node] : prev_nodes) {
            if (next_nodes.contains(key) ||
                animation_state_->exit_ghosts.size() >= kMaxExitGhosts) {
                continue;
            }
            if (AnimationState::HasExitingAncestor(previous, *prev_node, &next_nodes, nullptr)) {
                continue;
            }
            if (auto ghost = AnimationState::CreateExitGhost(
                    *prev_node, previous.animation_state_.get(), animation_state_->clock, theme_,
                    key, *previous.render_tree_, previous.font_, now)) {
                animation_state_->exit_ghosts.push_back(std::move(ghost));
                any_started = true;
            }
        }
    }

    if (reactive_adopted) {
        animation_state_->RebuildReactiveOverridesMap();
    }

    if (any_started) {
        if (reactive_layout_changed) {
            input_dirty_ = true;
            Invalidate(Dirty::Layout | Dirty::Paint | Dirty::Composite);
        } else {
            Invalidate(Dirty::Paint);
        }
        RecordAnimationSample(now);
    }
}

void Scene::CaptureRegionExitGhosts(const std::vector<const Node *> &removed)
{
    if (!animation_state_ || !render_tree_ || removed.empty() ||
        (theme_ && contracts::IsReducedMotion(theme_->motion))) {
        return;
    }

    const auto now = animation_state_->clock.NowNs();
    bool any_started = false;
    for (const Node *node : removed) {
        if (!node || !IsVisible(*node) || animation_state_->exit_ghosts.size() >= kMaxExitGhosts) {
            continue;
        }
        if (AnimationState::HasExitingAncestor(*this, *node, nullptr, &removed)) {
            continue;
        }
        const std::uint64_t key = AnimationState::LifecycleIdentity(*node);
        if (auto ghost = AnimationState::CreateExitGhost(*node, animation_state_.get(),
                                                         animation_state_->clock, theme_, key,
                                                         *render_tree_, font_, now)) {
            animation_state_->exit_ghosts.push_back(std::move(ghost));
            any_started = true;
        }
    }
    if (any_started) {
        Invalidate(Dirty::Paint);
        RecordAnimationSample(now);
    }
}

void Scene::SpawnRegionEnterTracks(const std::vector<const Node *> &added, std::uint64_t now)
{
    if (!animation_state_ || added.empty() ||
        (theme_ && contracts::IsReducedMotion(theme_->motion))) {
        return;
    }

    bool any_started = false;
    for (const Node *raw : added) {
        if (!raw) {
            continue;
        }
        Node *node = EditNode(raw->id);
        if (!node || !IsVisible(*node)) {
            continue;
        }
        const std::uint64_t key = AnimationState::LifecycleIdentity(*node);
        std::unique_ptr<AnimationState::ExitGhost> interrupted;
        if (key != 0U) {
            const auto found = std::find_if(
                animation_state_->exit_ghosts.begin(), animation_state_->exit_ghosts.end(),
                [key](const auto &g) { return g && g->source_key == key; });
            if (found != animation_state_->exit_ghosts.end()) {
                interrupted = std::move(*found);
                animation_state_->exit_ghosts.erase(found);
            }
        }
        any_started |=
            animation_state_->StartEnterTracksForNode(theme_, *node, interrupted.get(), now);
    }
    if (any_started) {
        Invalidate(Dirty::Paint);
        RecordAnimationSample(now);
    }
}

void Scene::CollectExitGhostImages(std::set<std::uint64_t> &out) const
{
    if (!animation_state_) {
        return;
    }
    for (const auto &ghost : animation_state_->exit_ghosts) {
        if (!ghost) {
            continue;
        }
        for (const auto id : ghost->image_ids) {
            if (id) {
                out.insert(id.value);
            }
        }
    }
}

std::vector<contracts::DrawCommand> Scene::BuildExitGhostCommands() const
{
    std::vector<contracts::DrawCommand> out;
    if (!animation_state_ || animation_state_->exit_ghosts.empty()) {
        return out;
    }

    std::size_t total = 0;
    for (const auto &owned : animation_state_->exit_ghosts) {
        const auto &ghost = *owned;
        if (ghost.current.opacity > 0.001 && !ghost.paint.commands.empty()) {
            total += ghost.paint.context_before.size() + ghost.paint.commands.size() +
                     ghost.paint.context_after.size() + 4U;
        }
    }
    out.reserve(total);

    for (const auto &owned : animation_state_->exit_ghosts) {
        const auto &ghost = *owned;
        if (ghost.current.opacity <= 0.001 || ghost.paint.commands.empty()) {
            continue;
        }
        out.insert(out.end(), ghost.paint.context_before.begin(), ghost.paint.context_before.end());
        out.emplace_back(PaintTransform(ghost.paint.bounds, ghost.current));
        out.emplace_back(contracts::PushOpacity{ghost.current.opacity});
        out.insert(out.end(), ghost.paint.commands.begin(), ghost.paint.commands.end());
        out.emplace_back(contracts::PopOpacity{});
        out.emplace_back(contracts::PopTransform{});
        out.insert(out.end(), ghost.paint.context_after.begin(), ghost.paint.context_after.end());
    }
    return out;
}

} // namespace prism::runtime
