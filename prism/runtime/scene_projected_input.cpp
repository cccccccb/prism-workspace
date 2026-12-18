#include "scene_contour_p.hpp"
#include "scene_p.hpp"
#include "scene_projected_input_p.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace prism::runtime {
SnapshotHitTester::SnapshotHitTester(const Scene &scene, const SceneSnapshot &snapshot,
                                     bool separate_surface, contracts::NodeId native_root,
                                     bool close_popup_unavailable) noexcept
    : scene_(scene), snapshot_(snapshot), separate_surface_(separate_surface),
      native_root_(native_root), close_popup_unavailable_(close_popup_unavailable)
{
}

std::optional<HitResult> SnapshotHitTester::HitTest(contracts::LogicalPoint point) const
{
    if (!scene_.root_ || !std::isfinite(point.x) || !std::isfinite(point.y) ||
        !scene_detail::Inside({0, 0, scene_.viewport_.width, scene_.viewport_.height}, point)) {
        return std::nullopt;
    }
    return HitNode(scene_.root_->id, point);
}

std::optional<HitResult> SnapshotHitTester::HitNode(contracts::NodeId id,
                                                    contracts::LogicalPoint point) const
{
    const auto *node = scene_.Find(id);
    if (!node || !scene_.CanTraverseOwnerModal(*node) || !node->Content().enabled ||
        node->Content().kind == Kind::Visual || (separate_surface_ && id == native_root_)) {
        return std::nullopt;
    }
    if (close_popup_unavailable_ && scene_.active_popup_ && id == scene_.active_popup_) {
        return std::nullopt;
    }

    const auto &item = snapshot_.Get(id);
    if (!item.style.visible) {
        return std::nullopt;
    }

    const bool clip =
        IsPopupKind(item.kind) || item.kind == Kind::ScrollView || item.style.ClipsContent();
    const bool rounded_inside =
        SceneShapeContains({{item.bounds, item.style.radius}, item.contour}, point);
    if (clip && !rounded_inside) {
        return std::nullopt;
    }

    for (auto it = item.children.rbegin(); it != item.children.rend(); ++it) {
        if (auto hit = HitNode(*it, point)) {
            return hit;
        }
    }

    if (rounded_inside &&
        (!scene_.InputAction(*node).empty() ||
         (item.kind == Kind::InteractionTarget || item.kind == Kind::ScrollView ||
          IsPopupKind(item.kind))) &&
        scene_.IsInteractive(id)) {
        return HitResult{id, {point.x - item.bounds.x, point.y - item.bounds.y}};
    }
    return std::nullopt;
}

ProjectedStateAccumulator::ProjectedStateAccumulator(const Scene &scene) noexcept : scene_(scene)
{
}

void ProjectedStateAccumulator::Reserve(std::size_t count)
{
    entries_.reserve(count);
}

void ProjectedStateAccumulator::SeedTargets(const std::vector<contracts::NodeId> &targets)
{
    for (const auto id : targets) {
        FindOrAdd(id);
    }
}

InteractionState *ProjectedStateAccumulator::FindOrAdd(contracts::NodeId id)
{
    if (!id) {
        return nullptr;
    }
    for (auto &[node_id, state] : entries_) {
        if (node_id == id) {
            return &state;
        }
    }

    const auto *node = scene_.Find(id);
    if (!node) {
        return nullptr;
    }

    InteractionState base;
    base.enabled = scene_.IsEnabled(*node);
    base.selected = scene_.Selected(*node);
    entries_.emplace_back(id, base);
    return &entries_.back().second;
}

std::vector<std::pair<contracts::NodeId, InteractionState>>
ProjectedStateAccumulator::Take() noexcept
{
    return std::move(entries_);
}

ProjectedInputEvaluator::ProjectedInputEvaluator(const Scene &scene,
                                                 const Scene::BuildPreparation &work)
    : scene_(scene), work_(work),
      closed_popup_(work.close_popup_unavailable ? scene.Find(scene.active_popup_) : nullptr),
      hit_tester_(scene, work.snapshot, work.separate_surface, work.native_root,
                  work.close_popup_unavailable)
{
}

bool ProjectedInputEvaluator::IsAvailable(contracts::NodeId id) const
{
    const auto *node = scene_.Find(id);
    return node && (!closed_popup_ || !scene_.DescendantOf(node, *closed_popup_)) &&
           scene_.IsInteractive(id);
}

void ProjectedInputEvaluator::ResolvePointerHits()
{
    const auto &pointers = scene_.input_state_->pointers;
    projected_hovered_.clear();
    projected_hovered_.reserve(pointers.size());

    for (const auto &pointer : pointers) {
        contracts::NodeId hovered{};
        if (pointer.inside) {
            const auto hit = pointer.submitted
                                 ? scene_.InputHit(pointer.position, pointer.snapshot, true)
                                 : hit_tester_.HitTest(pointer.position);
            if (hit && IsAvailable(hit->node) &&
                (!pointer.submitted || scene_.IsInteractive(hit->node, pointer.snapshot.get()))) {
                hovered = hit->node;
            }
        }
        projected_hovered_.push_back(hovered);
    }
}

void ProjectedInputEvaluator::ResolveFocusTargets()
{
    projected_focus_ = scene_.input_state_->focus;
    if (closed_popup_) {
        std::erase_if(projected_focus_, [this](const Scene::InputState::Focus &entry) {
            return entry.seat == scene_.popup_seat_ ||
                   scene_.DescendantOf(scene_.Find(entry.node), *closed_popup_);
        });
        const auto anchor_id = closed_popup_->runtime.popup_anchor;
        if (IsAvailable(anchor_id)) {
            projected_focus_.push_back({scene_.popup_seat_, anchor_id, true});
        }
    }
    std::erase_if(projected_focus_, [this](const Scene::InputState::Focus &entry) {
        return !IsAvailable(entry.node);
    });
}

void ProjectedInputEvaluator::ResolveTouchHits()
{
    const auto &touches = scene_.input_state_->touches;
    projected_touch_inside_.clear();
    projected_touch_inside_.reserve(touches.size());

    for (const auto &touch : touches) {
        const auto hit = touch.submitted ? scene_.InputHit(touch.position, touch.snapshot, true)
                                         : hit_tester_.HitTest(touch.position);
        projected_touch_inside_.push_back(hit && hit->node == touch.captured &&
                                          IsAvailable(hit->node));
    }
}

void ProjectedInputEvaluator::ApplyPointerChannel(ProjectedStateAccumulator &accumulator) const
{
    const auto &pointers = scene_.input_state_->pointers;
    for (std::size_t i = 0; i < pointers.size(); ++i) {
        const auto &pointer = pointers[i];
        const auto hovered = projected_hovered_[i];
        if (auto *state = accumulator.FindOrAdd(hovered)) {
            state->hovered = true;
        }
        if (pointer.captured && IsAvailable(pointer.captured) &&
            scene_.IsGestureActive(pointer.gesture)) {
            if (auto *state = accumulator.FindOrAdd(pointer.captured)) {
                state->captured = true;
                state->dragging = state->dragging || scene_.IsDragging(pointer.gesture);
                state->pressed = state->pressed || hovered == pointer.captured;
            }
        }
    }
}

void ProjectedInputEvaluator::ApplySliderChannel(ProjectedStateAccumulator &accumulator) const
{
    for (const auto &slider : scene_.input_state_->sliders) {
        if (!slider.terminal && IsAvailable(slider.node)) {
            if (auto *state = accumulator.FindOrAdd(slider.node)) {
                state->pressed = true;
                state->captured = state->captured || slider.key == 0;
                state->dragging = state->dragging || slider.key == 0;
            }
        }
    }
}

void ProjectedInputEvaluator::ApplyFocusChannel(ProjectedStateAccumulator &accumulator) const
{
    for (const auto &focus : projected_focus_) {
        if (auto *state = accumulator.FindOrAdd(focus.node)) {
            state->focused = true;
            state->focusVisible = state->focusVisible || focus.visible;
        }
    }
}

void ProjectedInputEvaluator::ApplyKeyChannel(ProjectedStateAccumulator &accumulator) const
{
    for (const auto &key : scene_.input_state_->keys) {
        if (IsAvailable(key.node)) {
            if (auto *state = accumulator.FindOrAdd(key.node)) {
                state->pressed = true;
            }
        }
    }
}

void ProjectedInputEvaluator::ApplyTouchChannel(ProjectedStateAccumulator &accumulator) const
{
    const auto &touches = scene_.input_state_->touches;
    for (std::size_t i = 0; i < touches.size(); ++i) {
        const auto &touch = touches[i];
        if (touch.captured && IsAvailable(touch.captured) &&
            scene_.IsGestureActive(touch.gesture)) {
            if (auto *state = accumulator.FindOrAdd(touch.captured)) {
                state->captured = true;
                state->dragging = state->dragging || scene_.IsDragging(touch.gesture);
                state->pressed = state->pressed || projected_touch_inside_[i];
            }
        }
    }
}

std::vector<std::pair<contracts::NodeId, InteractionState>> ProjectedInputEvaluator::Evaluate()
{
    ResolvePointerHits();
    ResolveFocusTargets();
    ResolveTouchHits();

    ProjectedStateAccumulator accumulator(scene_);
    accumulator.Reserve(scene_.input_state_->active.size() + scene_.input_state_->pointers.size() +
                        2);
    accumulator.SeedTargets(scene_.input_state_->active);

    static constexpr std::array<ChannelContributor, 5> kChannels = {
        &ProjectedInputEvaluator::ApplyPointerChannel, &ProjectedInputEvaluator::ApplySliderChannel,
        &ProjectedInputEvaluator::ApplyFocusChannel,   &ProjectedInputEvaluator::ApplyKeyChannel,
        &ProjectedInputEvaluator::ApplyTouchChannel,
    };
    for (const auto contributor : kChannels) {
        (this->*contributor)(accumulator);
    }

    return accumulator.Take();
}
} // namespace prism::runtime
