#include "prism/runtime/scene_snapshot.hpp"
#include "scene_build_p.hpp"
#include "scene_p.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace prism::runtime {
namespace {

constexpr double kFlipDeltaEps = 0.5;
constexpr double kFlipSampleEps = 1e-3;
constexpr double kFlipVelocityEps = 1.0;
constexpr double kFlipMaxDelta = 16384.0;

bool RectValid(const contracts::LogicalRect &r) noexcept
{
    return std::isfinite(r.x) && std::isfinite(r.y) && std::isfinite(r.width) &&
           std::isfinite(r.height) && r.width > 0.0 && r.height > 0.0;
}

contracts::LogicalRect ClampFlipRect(double x, double y, double w, double h) noexcept
{
    return {x, y, std::max(1.0, w), std::max(1.0, h)};
}

std::uint64_t DisambiguateFlipKey(std::uint64_t base_key,
                                  std::unordered_map<std::uint64_t, std::uint32_t> &occurrences)
{
    const std::uint32_t ordinal = occurrences[base_key]++;
    if (ordinal == 0U) {
        return base_key;
    }
    const std::uint64_t h =
        base_key ^ (static_cast<std::uint64_t>(ordinal) * 0x9E3779B97F4A7C15ULL);
    return h == 0U ? 1ULL : h;
}

bool StartAxisTimeline(animation::ScalarTimeline &timeline, double delta, double velocity,
                       const animation::MotionSpec &motion, std::uint64_t now)
{
    if (std::abs(delta) <= kFlipSampleEps && std::abs(velocity) <= kFlipVelocityEps) {
        return false;
    }
    return timeline.StartAt(delta, 0.0, velocity, motion, now);
}

void SampleAxisLive(animation::ScalarTimeline &timeline, std::uint64_t now, double fallback_val,
                    double fallback_vel, double &out_val, double &out_vel) noexcept
{
    if (timeline.State() != animation::MotionState::Running) {
        out_val = fallback_val;
        out_vel = fallback_vel;
        return;
    }
    const auto sample = timeline.SampleAt(now);
    if (sample.state == animation::MotionState::Finished || !std::isfinite(sample.value)) {
        out_val = 0.0;
        out_vel = 0.0;
        return;
    }
    out_val = sample.value;
    out_vel = std::isfinite(sample.velocity) ? sample.velocity : 0.0;
}

bool AdvanceAxis(animation::ScalarTimeline &timeline, std::uint64_t now, double &stored,
                 double &stored_vel, bool &any_running) noexcept
{
    if (timeline.State() != animation::MotionState::Running) {
        stored_vel = 0.0;
        if (std::abs(stored) > kFlipSampleEps) {
            stored = 0.0;
            return true;
        }
        stored = 0.0;
        return false;
    }
    const auto sample = timeline.SampleAt(now);
    const double next =
        (sample.state == animation::MotionState::Finished || !std::isfinite(sample.value))
            ? 0.0
            : sample.value;
    const bool changed = std::abs(next - stored) > kFlipSampleEps;
    stored = next;
    if (sample.state == animation::MotionState::Running) {
        stored_vel = std::isfinite(sample.velocity) ? sample.velocity : 0.0;
        any_running = true;
    } else {
        stored_vel = 0.0;
    }
    return changed;
}

void ApplyFlipVisualToSnapshot(SnapshotNode &item, double dx, double dy, double dw, double dh,
                               bool box_morph) noexcept
{
    if (box_morph) {
        item.flip_bounds_override = ClampFlipRect(item.bounds.x + dx, item.bounds.y + dy,
                                                  item.bounds.width + dw, item.bounds.height + dh);
        return;
    }
    item.presentation.translate_x += dx;
    item.presentation.translate_y += dy;
    item.presentation_scope_override = true;
}

} // namespace

bool Scene::AnimationState::SubtreeHasBackdrop(const Scene &scene, const Node &node) noexcept
{
    if (node.Content().style.backdrop_blur > 0.0) {
        return true;
    }
    std::vector<const Node *> stack;
    for (const auto *child : scene.Children(node)) {
        stack.push_back(child);
    }
    while (!stack.empty()) {
        const auto *cur = stack.back();
        stack.pop_back();
        if (!cur || !scene.IsVisible(*cur)) {
            continue;
        }
        if (cur->Content().style.backdrop_blur > 0.0) {
            return true;
        }
        for (const auto *child : scene.Children(*cur)) {
            stack.push_back(child);
        }
    }
    return false;
}

bool Scene::AnimationState::ReadFlipTrackState(const Node &target, AnimationState *live_anim,
                                               const AnimationState *const_anim, std::uint64_t now,
                                               double &dx, double &dy, double &dw, double &dh,
                                               double &vx, double &vy, double &vw, double &vh,
                                               bool &is_morph) noexcept
{
    if (live_anim) {
        const auto it = live_anim->flip_tracks.find(target.id.index);
        if (it == live_anim->flip_tracks.end() || it->second->node != target.id) {
            return false;
        }
        is_morph = it->second->box_morph;
        it->second->SampleLive(now, dx, dy, dw, dh, vx, vy, vw, vh);
        return true;
    }
    if (!const_anim) {
        return false;
    }
    const auto it = const_anim->flip_tracks.find(target.id.index);
    if (it == const_anim->flip_tracks.end() || it->second->node != target.id) {
        return false;
    }
    const auto &tr = *it->second;
    is_morph = tr.box_morph;
    dx = tr.dx;
    dy = tr.dy;
    dw = tr.box_morph ? tr.dw : 0.0;
    dh = tr.box_morph ? tr.dh : 0.0;
    vx = tr.vx;
    vy = tr.vy;
    vw = tr.box_morph ? tr.vw : 0.0;
    vh = tr.box_morph ? tr.vh : 0.0;
    return true;
}

Scene::AnimationState::FlipOrigin Scene::AnimationState::ComputeWorldVisualOrigin(
    const Scene &scene, const Node &node, AnimationState *live_anim,
    const AnimationState *const_anim, std::uint64_t now) noexcept
{
    FlipOrigin origin;
    origin.visual_rect = node.layout.bounds;
    if ((!live_anim && !const_anim) || !RectValid(origin.visual_rect)) {
        return origin;
    }

    double dx = 0.0;
    double dy = 0.0;
    double dw = 0.0;
    double dh = 0.0;
    double vx = 0.0;
    double vy = 0.0;
    double vw = 0.0;
    double vh = 0.0;
    bool is_morph = false;
    if (ReadFlipTrackState(node, live_anim, const_anim, now, dx, dy, dw, dh, vx, vy, vw, vh,
                           is_morph)) {
        origin.visual_rect.x += dx;
        origin.visual_rect.y += dy;
        origin.vx += vx;
        origin.vy += vy;
        if (is_morph) {
            origin.visual_rect.width = std::max(1.0, origin.visual_rect.width + dw);
            origin.visual_rect.height = std::max(1.0, origin.visual_rect.height + dh);
            origin.vw = vw;
            origin.vh = vh;
        }
    }

    for (const Node *anc = scene.Parent(node); anc; anc = scene.Parent(*anc)) {
        double adx = 0.0;
        double ady = 0.0;
        double adw = 0.0;
        double adh = 0.0;
        double avx = 0.0;
        double avy = 0.0;
        double avw = 0.0;
        double avh = 0.0;
        bool anc_morph = false;
        if (!ReadFlipTrackState(*anc, live_anim, const_anim, now, adx, ady, adw, adh, avx, avy, avw,
                                avh, anc_morph) ||
            anc_morph) {
            continue;
        }
        origin.visual_rect.x += adx;
        origin.visual_rect.y += ady;
        origin.vx += avx;
        origin.vy += avy;
    }
    return origin;
}

bool Scene::AnimationState::FlipTrack::Running() const noexcept
{
    return tx.State() == animation::MotionState::Running ||
           ty.State() == animation::MotionState::Running ||
           tw.State() == animation::MotionState::Running ||
           th.State() == animation::MotionState::Running;
}

void Scene::AnimationState::FlipTrack::SampleLive(std::uint64_t now, double &out_dx, double &out_dy,
                                                  double &out_dw, double &out_dh, double &out_vx,
                                                  double &out_vy, double &out_vw,
                                                  double &out_vh) noexcept
{
    SampleAxisLive(tx, now, dx, vx, out_dx, out_vx);
    SampleAxisLive(ty, now, dy, vy, out_dy, out_vy);
    if (box_morph) {
        SampleAxisLive(tw, now, dw, vw, out_dw, out_vw);
        SampleAxisLive(th, now, dh, vh, out_dh, out_vh);
    } else {
        out_dw = 0.0;
        out_dh = 0.0;
        out_vw = 0.0;
        out_vh = 0.0;
    }
}

bool Scene::AnimationState::FlipTrack::Advance(std::uint64_t now, bool &out_changed)
{
    bool any_running = false;
    bool changed = false;
    changed |= AdvanceAxis(tx, now, dx, vx, any_running);
    changed |= AdvanceAxis(ty, now, dy, vy, any_running);
    if (box_morph) {
        changed |= AdvanceAxis(tw, now, dw, vw, any_running);
        changed |= AdvanceAxis(th, now, dh, vh, any_running);
    } else {
        dw = 0.0;
        dh = 0.0;
        vw = 0.0;
        vh = 0.0;
    }
    out_changed = changed;
    return any_running;
}

void Scene::AnimationState::FlipTrack::UpdateDeadline(std::uint64_t now,
                                                      std::uint64_t &next) const noexcept
{
    if (tx.State() == animation::MotionState::Running) {
        scene_detail::AccumulateDeadline(tx, now, next);
    }
    if (ty.State() == animation::MotionState::Running) {
        scene_detail::AccumulateDeadline(ty, now, next);
    }
    if (box_morph && tw.State() == animation::MotionState::Running) {
        scene_detail::AccumulateDeadline(tw, now, next);
    }
    if (box_morph && th.State() == animation::MotionState::Running) {
        scene_detail::AccumulateDeadline(th, now, next);
    }
}

bool Scene::AnimationState::HasSharedKeyInSet(
    const Scene &scene, const Node &node, const std::unordered_set<std::uint64_t> &keys) noexcept
{
    if (keys.empty()) {
        return false;
    }
    for (const Node *cur = &node; cur; cur = scene.Parent(*cur)) {
        const std::uint64_t sk = cur->Content().descriptor->shared_key;
        if (sk != 0U && keys.contains(sk)) {
            return true;
        }
    }
    return false;
}

void Scene::AnimationState::CaptureFlipOrigins(const Scene &source, std::uint64_t now)
{
    pending_shared_flips.clear();
    pending_keyed_flips.clear();
    suppress_next_flip = false;

    std::unordered_map<std::uint64_t, std::uint32_t> key_occ;
    for (const Node *node : source.nodes_) {
        if (!node || !source.IsVisible(*node) || !RectValid(node->layout.bounds)) {
            continue;
        }
        const auto &desc = *node->Content().descriptor;
        const std::uint64_t sk = desc.shared_key;
        const std::uint64_t raw_lkey = LifecycleIdentity(*node);
        if (sk == 0U && desc.layout_motion.empty()) {
            continue;
        }

        const auto origin =
            ComputeWorldVisualOrigin(source, *node, source.animation_state_.get(), nullptr, now);
        if (sk != 0U) {
            pending_shared_flips.emplace(sk, origin);
        }
        if (raw_lkey != 0U && !desc.layout_motion.empty()) {
            pending_keyed_flips.emplace(DisambiguateFlipKey(raw_lkey, key_occ), origin);
        }
    }
}

void Scene::AnimationState::RecordRegionFlipNode(
    const Scene &source, const Node *node, std::uint64_t now,
    std::unordered_map<std::uint64_t, std::uint32_t> &key_occ)
{
    if (!node || !source.IsVisible(*node) || !RectValid(node->layout.bounds)) {
        return;
    }
    const auto &desc = *node->Content().descriptor;
    const std::uint64_t sk = desc.shared_key;
    const std::uint64_t raw_lkey = LifecycleIdentity(*node);
    if (sk == 0U && desc.layout_motion.empty()) {
        return;
    }
    const auto origin = ComputeWorldVisualOrigin(source, *node, this, nullptr, now);
    if (sk != 0U) {
        pending_shared_flips.insert_or_assign(sk, origin);
    }
    if (raw_lkey != 0U && !desc.layout_motion.empty()) {
        pending_keyed_flips.insert_or_assign(DisambiguateFlipKey(raw_lkey, key_occ), origin);
    }
}

void Scene::AnimationState::CaptureRegionFlipOrigins(
    const Scene &source, const std::vector<const Node *> &removed,
    const std::vector<std::pair<Node *, Node *>> &pairs, std::uint64_t now)
{
    suppress_next_flip = false;
    std::unordered_map<std::uint64_t, std::uint32_t> key_occ;
    for (const Node *node : removed) {
        RecordRegionFlipNode(source, node, now, key_occ);
    }
    for (const auto &[live, candidate] : pairs) {
        (void)candidate;
        RecordRegionFlipNode(source, live, now, key_occ);
    }
}

void Scene::AnimationState::PrepareFlips(const Scene &scene, SceneSnapshot &snapshot,
                                         bool layout_changed, std::vector<PreparedFlipStart> &out,
                                         bool &out_composite) const
{
    out.clear();
    out_composite = false;

    if (!snapshot.root || snapshot.nodes.empty() ||
        (scene.theme_ && contracts::IsReducedMotion(scene.theme_->motion))) {
        return;
    }

    const bool has_pending = !pending_shared_flips.empty() || !pending_keyed_flips.empty();
    const bool reconcile = layout_changed && !suppress_next_flip;
    if (!reconcile && flip_tracks.empty()) {
        return;
    }

    const std::size_t n = snapshot.nodes.size();
    std::vector<std::uint32_t> order;
    order.reserve(n);
    std::vector<std::uint8_t> visible(n, 0U);
    std::vector<contracts::LogicalPoint> anc_shift(n, {0.0, 0.0});
    std::vector<contracts::LogicalPoint> anc_vel(n, {0.0, 0.0});

    if (snapshot.root.index < n) {
        order.push_back(snapshot.root.index);
        visible[snapshot.root.index] = snapshot.nodes[snapshot.root.index].style.visible ? 1U : 0U;
    }
    for (std::size_t head = 0; head < order.size(); ++head) {
        const std::uint32_t idx = order[head];
        const auto &item = snapshot.nodes[idx];
        const std::uint8_t parent_vis = visible[idx];
        for (const auto child_id : item.children) {
            if (!child_id || child_id.index >= n) {
                continue;
            }
            visible[child_id.index] =
                (parent_vis && snapshot.nodes[child_id.index].style.visible) ? 1U : 0U;
            order.push_back(child_id.index);
        }
    }

    const std::uint64_t now = clock.NowNs();
    std::unordered_map<std::uint64_t, std::uint32_t> key_occ;

    for (const std::uint32_t idx : order) {
        auto &item = snapshot.nodes[idx];
        if (item.parent && item.parent.index < n) {
            anc_shift[idx] = anc_shift[item.parent.index];
            anc_vel[idx] = anc_vel[item.parent.index];
        }
        if (!visible[idx]) {
            continue;
        }
        const Node *node = scene.Find(item.id);
        if (!node) {
            continue;
        }

        if (!reconcile) {
            const auto it = flip_tracks.find(idx);
            if (it != flip_tracks.end() && it->second->node == item.id) {
                const auto &tr = *it->second;
                ApplyFlipVisualToSnapshot(item, tr.dx, tr.dy, tr.dw, tr.dh, tr.box_morph);
                if (!tr.box_morph) {
                    anc_shift[idx].x += tr.dx;
                    anc_shift[idx].y += tr.dy;
                }
            }
            continue;
        }

        const auto &desc = *node->Content().descriptor;
        if (desc.layout_motion.empty() || !RectValid(item.bounds)) {
            continue;
        }
        const auto motion = scene_detail::ResolveThemeMotion(scene.theme_, desc.layout_motion);
        if (motion.IsInstant()) {
            continue;
        }

        const std::uint64_t raw_lkey = LifecycleIdentity(*node);
        const std::uint64_t dkey = raw_lkey != 0U ? DisambiguateFlipKey(raw_lkey, key_occ) : 0U;

        std::optional<FlipOrigin> prev_origin;
        if (desc.shared_key != 0U) {
            if (const auto sit = pending_shared_flips.find(desc.shared_key);
                sit != pending_shared_flips.end()) {
                prev_origin = sit->second;
            }
        }
        if (!prev_origin && dkey != 0U) {
            if (const auto kit = pending_keyed_flips.find(dkey); kit != pending_keyed_flips.end()) {
                prev_origin = kit->second;
            }
        }
        if (!prev_origin && !has_pending && RectValid(node->layout.bounds)) {
            prev_origin = ComputeWorldVisualOrigin(scene, *node, nullptr, this, now);
        }
        if (!prev_origin || !RectValid(prev_origin->visual_rect)) {
            continue;
        }

        const double wdx = prev_origin->visual_rect.x - item.bounds.x;
        const double wdy = prev_origin->visual_rect.y - item.bounds.y;
        const double dw = prev_origin->visual_rect.width - item.bounds.width;
        const double dh = prev_origin->visual_rect.height - item.bounds.height;
        const double local_dx = wdx - anc_shift[idx].x;
        const double local_dy = wdy - anc_shift[idx].y;
        const double local_vx = prev_origin->vx - anc_vel[idx].x;
        const double local_vy = prev_origin->vy - anc_vel[idx].y;

        if (!std::isfinite(local_dx) || !std::isfinite(local_dy) || !std::isfinite(dw) ||
            !std::isfinite(dh) || std::abs(local_dx) > kFlipMaxDelta ||
            std::abs(local_dy) > kFlipMaxDelta || std::abs(dw) > kFlipMaxDelta ||
            std::abs(dh) > kFlipMaxDelta) {
            continue;
        }

        const bool size_changed = std::abs(dw) > kFlipDeltaEps || std::abs(dh) > kFlipDeltaEps;
        const bool pos_changed =
            std::abs(local_dx) > kFlipDeltaEps || std::abs(local_dy) > kFlipDeltaEps;
        const bool has_vel = std::abs(local_vx) > kFlipVelocityEps ||
                             std::abs(local_vy) > kFlipVelocityEps ||
                             std::abs(prev_origin->vw) > kFlipVelocityEps ||
                             std::abs(prev_origin->vh) > kFlipVelocityEps;
        if (!size_changed && !pos_changed && !has_vel) {
            continue;
        }

        const bool box_morph = size_changed;
        const bool has_backdrop = SubtreeHasBackdrop(scene, *node);
        out.push_back({item.id, item.bounds, local_dx, local_dy, box_morph ? dw : 0.0,
                       box_morph ? dh : 0.0, local_vx, local_vy, box_morph ? prev_origin->vw : 0.0,
                       box_morph ? prev_origin->vh : 0.0, box_morph, has_backdrop});
        if (has_backdrop) {
            out_composite = true;
        }

        ApplyFlipVisualToSnapshot(item, local_dx, local_dy, box_morph ? dw : 0.0,
                                  box_morph ? dh : 0.0, box_morph);
        if (!box_morph) {
            anc_shift[idx].x += local_dx;
            anc_shift[idx].y += local_dy;
            anc_vel[idx].x += local_vx;
            anc_vel[idx].y += local_vy;
        }
    }
}

void Scene::AnimationState::CommitPreparedFlips(Scene &scene,
                                                const std::vector<PreparedFlipStart> &prepared,
                                                bool layout_changed, std::uint64_t now)
{
    if (!layout_changed) {
        return;
    }

    const bool was_suppressed = suppress_next_flip;
    pending_shared_flips.clear();
    pending_keyed_flips.clear();
    suppress_next_flip = false;

    if (was_suppressed) {
        for (auto &[idx, tr] : flip_tracks) {
            (void)idx;
            if (const Node *node = scene.Find(tr->node)) {
                tr->target_bounds = node->layout.bounds;
            }
        }
        return;
    }

    if (prepared.empty()) {
        if (ClearFlipTracks(scene)) {
            scene.input_dirty_ = true;
            scene.Invalidate(Dirty::Composite);
        }
        return;
    }

    std::unordered_set<std::uint32_t> active_indices;
    active_indices.reserve(prepared.size());
    for (const auto &p : prepared) {
        active_indices.insert(p.node.index);
    }

    for (auto it = flip_tracks.begin(); it != flip_tracks.end();) {
        if (!active_indices.contains(it->first)) {
            if (Node *node = scene.EditNode(it->second->node); node && scene.IsVisible(*node)) {
                ++node->revision;
            }
            it = flip_tracks.erase(it);
        } else {
            ++it;
        }
    }

    bool any_started = false;
    for (const auto &p : prepared) {
        Node *node = scene.EditNode(p.node);
        if (!node || !scene.IsVisible(*node)) {
            flip_tracks.erase(p.node.index);
            continue;
        }
        const auto motion = scene_detail::ResolveThemeMotion(
            scene.theme_, node->Content().descriptor->layout_motion);
        if (motion.IsInstant()) {
            flip_tracks.erase(p.node.index);
            continue;
        }

        auto track = std::make_unique<FlipTrack>(clock, p.node);
        track->target_bounds = p.target_bounds;
        track->box_morph = p.box_morph;
        track->has_backdrop = p.has_backdrop;
        track->dx = p.dx;
        track->dy = p.dy;
        track->dw = p.dw;
        track->dh = p.dh;
        track->vx = p.vx;
        track->vy = p.vy;
        track->vw = p.vw;
        track->vh = p.vh;

        bool started = false;
        started |= StartAxisTimeline(track->tx, p.dx, p.vx, motion, now);
        started |= StartAxisTimeline(track->ty, p.dy, p.vy, motion, now);
        if (p.box_morph) {
            started |= StartAxisTimeline(track->tw, p.dw, p.vw, motion, now);
            started |= StartAxisTimeline(track->th, p.dh, p.vh, motion, now);
        }
        if (started && track->Running()) {
            flip_tracks.insert_or_assign(p.node.index, std::move(track));
            ++node->revision;
            any_started = true;
        } else {
            flip_tracks.erase(p.node.index);
        }
    }

    if (any_started) {
        scene.RecordAnimationSample(now);
    }
}

bool Scene::AnimationState::AdvanceFlipTracks(Scene &scene, std::uint64_t now, bool &out_composite)
{
    bool changed = false;
    for (auto it = flip_tracks.begin(); it != flip_tracks.end();) {
        auto &tr = *it->second;
        Node *node = scene.EditNode(tr.node);
        if (!node || !scene.IsVisible(*node)) {
            if (tr.has_backdrop) {
                out_composite = true;
            }
            it = flip_tracks.erase(it);
            changed = true;
            continue;
        }

        bool track_changed = false;
        const bool running = tr.Advance(now, track_changed);
        if (track_changed || !running) {
            ++node->revision;
            changed = true;
            if (tr.has_backdrop) {
                out_composite = true;
            }
        }
        if (!running) {
            it = flip_tracks.erase(it);
        } else {
            ++it;
        }
    }
    return changed;
}

void Scene::AnimationState::UpdateFlipDeadlines(std::uint64_t now,
                                                std::uint64_t &next) const noexcept
{
    for (const auto &[idx, owned] : flip_tracks) {
        (void)idx;
        owned->UpdateDeadline(now, next);
    }
}

void Scene::AnimationState::ApplyFlipToRegionShape(const Scene &scene, const Node &node,
                                                   contracts::LogicalRect &bounds) const noexcept
{
    if (flip_tracks.empty() || !RectValid(bounds)) {
        return;
    }
    if (const auto it = flip_tracks.find(node.id.index);
        it != flip_tracks.end() && it->second->node == node.id) {
        bounds.x += it->second->dx;
        bounds.y += it->second->dy;
        if (it->second->box_morph) {
            bounds.width = std::max(1.0, bounds.width + it->second->dw);
            bounds.height = std::max(1.0, bounds.height + it->second->dh);
        }
    }
    for (const Node *anc = scene.Parent(node); anc; anc = scene.Parent(*anc)) {
        const auto it = flip_tracks.find(anc->id.index);
        if (it == flip_tracks.end() || it->second->node != anc->id || it->second->box_morph) {
            continue;
        }
        bounds.x += it->second->dx;
        bounds.y += it->second->dy;
    }
}

bool Scene::AnimationState::ClearFlipTracks(Scene &scene) noexcept
{
    pending_shared_flips.clear();
    pending_keyed_flips.clear();
    if (flip_tracks.empty()) {
        return false;
    }
    bool composite = false;
    for (const auto &[idx, owned] : flip_tracks) {
        (void)idx;
        if (owned->has_backdrop) {
            composite = true;
        }
        if (Node *node = scene.EditNode(owned->node); node && scene.IsVisible(*node)) {
            ++node->revision;
        }
    }
    flip_tracks.clear();
    return composite;
}

bool Scene::AnimationState::DropFlipNodes(Scene &scene,
                                          const std::vector<const Node *> &nodes) noexcept
{
    bool composite = false;
    for (const Node *node : nodes) {
        if (!node) {
            continue;
        }
        if (const auto it = flip_tracks.find(node->id.index);
            it != flip_tracks.end() && it->second->node == node->id) {
            if (it->second->has_backdrop) {
                composite = true;
            }
            flip_tracks.erase(it);
        }
    }
    (void)scene;
    return composite;
}

void Scene::AnimationState::CancelHiddenFlipTracks(const Scene &scene) noexcept
{
    for (auto it = flip_tracks.begin(); it != flip_tracks.end();) {
        const Node *node = scene.Find(it->second->node);
        if (!node || !scene.IsVisible(*node)) {
            it = flip_tracks.erase(it);
        } else {
            ++it;
        }
    }
}

void Scene::AnimationState::OnViewportResized(Scene &scene) noexcept
{
    (void)ClearFlipTracks(scene);
    suppress_next_flip = true;
}

} // namespace prism::runtime
