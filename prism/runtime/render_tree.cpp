#include "prism/runtime/render_tree.hpp"
#include "prism/contracts/rounded_region.hpp"
#include "prism/runtime/control_registry.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace prism::runtime {
namespace {
bool SameBounds(contracts::LogicalRect a, contracts::LogicalRect b)
{
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

bool SameContour(const std::shared_ptr<const contracts::Contour> &a,
                 const std::shared_ptr<const contracts::Contour> &b)
{
    return a == b || (a && b && *a == *b);
}

static std::uint64_t HashMix64(std::uint64_t seed, std::uint64_t value) noexcept
{
    seed ^= value + 0x9e3779b97f4a7c15ULL + (seed << 6U) + (seed >> 2U);
    return seed;
}

static std::uint64_t ComputeSubtreeRevision(const RenderTree &tree, const RenderNode &node) noexcept
{
    std::uint64_t h = 0xcbf29ce484222325ULL;
    h = HashMix64(h, node.render_generation);
    h = HashMix64(h, node.visible ? 1ULL : 0ULL);
    h = HashMix64(h, node.clip ? 1ULL : 0ULL);
    h = HashMix64(h, node.presentation_scope ? 1ULL : 0ULL);
    h = HashMix64(h, node.cache_local_ink ? 1ULL : 0ULL);
    for (const auto child_id : node.children) {
        if (child_id && child_id.index < tree.nodes.size() &&
            tree.nodes[child_id.index].id == child_id) {
            h = HashMix64(h, tree.nodes[child_id.index].subtree_revision);
        }
    }
    return h ? h : 1ULL;
}

} // namespace

VisualContent::VisualContent(std::vector<Visual> values)
{
    if (!values.empty()) {
        values_ = std::make_shared<const std::vector<Visual>>(std::move(values));
    }
}

std::span<const Visual> VisualContent::Values() const noexcept
{
    return values_ ? std::span<const Visual>(*values_) : std::span<const Visual>{};
}

bool VisualContent::operator==(const VisualContent &other) const
{
    return values_ == other.values_ || (values_ && other.values_ && *values_ == *other.values_);
}

const RenderNode &RenderTree::Get(contracts::NodeId id) const
{
    if (!id || id.index >= nodes.size() || nodes[id.index].id != id) {
        throw std::out_of_range("Invalid render node");
    }
    return nodes[id.index];
}

namespace {

const RenderNode *FindPreviousNode(const RenderTree *previous, contracts::NodeId id) noexcept
{
    if (!previous || id.index >= previous->nodes.size()) {
        return nullptr;
    }
    const auto &candidate = previous->nodes[id.index];
    return candidate.id == id ? &candidate : nullptr;
}

bool CanReuseRenderNode(const RenderNode &old, const SnapshotNode &source, bool visible) noexcept
{
    const auto bounds = source.flip_bounds_override.value_or(source.bounds);
    const bool scope = source.presentation_scope_override.value_or(source.kind == Kind::Visual);
    return old.source_revision == source.revision && SameBounds(old.bounds, bounds) &&
           old.children == source.children && old.visible == visible &&
           old.presentation_scope == scope && old.presentation == source.presentation &&
           old.backdrop_blur == source.style.backdrop_blur &&
           SameContour(old.contour, source.contour);
}

bool SameRenderShell(const RenderNode &a, const RenderNode &b) noexcept
{
    return SameBounds(a.bounds, b.bounds) && a.visible == b.visible && a.clip == b.clip &&
           a.clip_radius == b.clip_radius && a.presentation_scope == b.presentation_scope &&
           a.backdrop_blur == b.backdrop_blur && a.cache_local_ink == b.cache_local_ink &&
           a.presentation == b.presentation && SameContour(a.contour, b.contour);
}

RenderNode InitRenderNodeHeader(const SnapshotNode &source, const RenderNode *old, bool visible,
                                double radius)
{
    const auto bounds = source.flip_bounds_override.value_or(source.bounds);
    RenderNode node;
    node.id = source.id;
    node.bounds = bounds;
    node.contour = source.contour;
    node.visible = visible;
    node.floating = IsFloatingKind(source.kind);
    node.has_floating_subtree = node.floating;
    node.clip = source.style.ClipsContent() || IsFloatingKind(source.kind) ||
                source.kind == Kind::ScrollView || source.kind == Kind::TextField ||
                source.kind == Kind::TextArea;
    node.clip_radius = radius;
    node.presentation_scope =
        source.presentation_scope_override.value_or(source.kind == Kind::Visual);
    node.backdrop_blur = source.style.backdrop_blur;
    if (source.cache_boundary && !source.flip_bounds_override &&
        source.style.backdrop_blur <= 0.0 && visible &&
        ui::MetaOf(source.kind).cache_policy != ui::CachePolicy::NoCache && bounds.width > 0.0 &&
        bounds.height > 0.0) {
        node.cache_local_ink = bounds;
    }
    node.presentation = source.presentation;
    node.children = source.children;
    node.source_revision = source.revision;
    node.render_generation = old ? old->render_generation + 1 : 1;
    return node;
}

void AppendShadowAndFillVisuals(const SnapshotNode &source, double radius,
                                std::vector<Visual> &visuals)
{
    const auto &style = source.style;
    for (const auto &shadow : style.shadows) {
        if (!shadow.inset && shadow.Visible()) {
            visuals.emplace_back(ShadowVisual{radius, shadow.blur, shadow.offset_y, shadow.color,
                                              false, shadow.offset_x, shadow.spread, shadow.style,
                                              shadow.gradient});
        }
    }
    if (style.background.a || style.background_gradient || source.kind == Kind::Visual) {
        if (radius > 0.0) {
            visuals.emplace_back(
                RoundedRectVisual{radius, style.background, style.background_gradient});
        } else {
            visuals.emplace_back(RectVisual{style.background, style.background_gradient});
        }
    }
}

void AppendBorderAndOverlayVisuals(const SceneSnapshot &snapshot, const SnapshotNode &source,
                                   double radius, std::vector<Visual> &visuals)
{
    const auto &style = source.style;
    const bool standard_control = !IsFloatingKind(source.kind) && !IsInteractionOwner(source.kind);

    if (standard_control && source.interaction.hovered && snapshot.controls.hover.a) {
        visuals.emplace_back(RoundedRectVisual{radius, snapshot.controls.hover, std::nullopt});
    }
    for (const auto &shadow : style.shadows) {
        if (shadow.inset && shadow.Visible()) {
            visuals.emplace_back(ShadowVisual{radius, shadow.blur, shadow.offset_y, shadow.color,
                                              true, shadow.offset_x, shadow.spread, shadow.style,
                                              shadow.gradient});
        }
    }
    if (style.border_width > 0.0 && (style.border_color.a || style.border_gradient)) {
        visuals.emplace_back(
            BorderVisual{radius, style.border_width, style.border_color, style.border_gradient});
    }
    const bool chromeless_editor =
        (source.kind == Kind::TextField || source.kind == Kind::TextArea) &&
        style.border_width <= 0.0 && style.background.a == 0 && !style.background_gradient;
    if (standard_control && !chromeless_editor && source.interaction.focusVisible &&
        snapshot.controls.focus_width > 0.0 && snapshot.controls.focus.a) {
        visuals.emplace_back(BorderVisual{radius, snapshot.controls.focus_width,
                                          snapshot.controls.focus, std::nullopt});
    }
}

void AppendContentVisuals(const SceneSnapshot &snapshot, const SnapshotNode &source, double radius,
                          std::vector<Visual> &visuals)
{
    const auto &behavior = ControlRegistry::Global().BehaviorFor(source.kind);
    if (behavior.emit_visuals) {
        VisualEmitContext ctx{snapshot, source, radius, visuals};
        behavior.emit_visuals(ctx);
    }
}

RenderNode BuildRenderNode(const SceneSnapshot &snapshot, const SnapshotNode &source,
                           const RenderTree *previous, bool visible)
{
    const RenderNode *old = FindPreviousNode(previous, source.id);
    if (old && CanReuseRenderNode(*old, source, visible)) {
        auto node = *old;
        node.contour = source.contour;
        return node;
    }

    const double radius =
        source.contour
            ? 0.0
            : contracts::NormalizeRoundedRegion({source.bounds, source.style.radius}).corner_radius;
    RenderNode node = InitRenderNodeHeader(source, old, visible, radius);
    if (!node.visible) {
        return node;
    }

    std::vector<Visual> visuals;
    visuals.reserve(6);
    AppendShadowAndFillVisuals(source, radius, visuals);
    AppendBorderAndOverlayVisuals(snapshot, source, radius, visuals);
    AppendContentVisuals(snapshot, source, radius, visuals);

    if (old && visuals.size() == old->visuals.Values().size() &&
        std::equal(visuals.begin(), visuals.end(), old->visuals.Values().begin())) {
        node.visuals = old->visuals;
        if (SameRenderShell(*old, node)) {
            node.render_generation = old->render_generation;
        }
        return node;
    }

    node.visuals = VisualContent(std::move(visuals));
    return node;
}

} // namespace

RenderTreeBuildWork::RenderTreeBuildWork(const SceneSnapshot &snapshot, const RenderTree *previous)
    : snapshot_(snapshot), previous_(previous), visible_(snapshot.nodes.size(), false)
{
    tree_.root = snapshot.root;
    if (previous) {
        tree_.paint_state = previous->paint_state;
    }
    tree_.nodes.reserve(snapshot.nodes.size());
    visible_.at(snapshot.root.index) = snapshot.Get(snapshot.root).style.visible;
    pending_.push_back({snapshot.root});
}

RenderTreeBuildWork::RenderTreeBuildWork(const SceneSnapshot &snapshot,
                                         std::shared_ptr<const RenderTree> previous)
    : snapshot_(snapshot), previous_owner_(std::move(previous)), previous_(previous_owner_.get()),
      visible_(snapshot.nodes.size(), false)
{
    tree_.root = snapshot.root;
    if (previous_) {
        tree_.paint_state = previous_->paint_state;
    }
    tree_.nodes.reserve(snapshot.nodes.size());
    visible_.at(snapshot.root.index) = snapshot.Get(snapshot.root).style.visible;
    pending_.push_back({snapshot.root});
}

bool RenderTreeBuildWork::Ready() const noexcept
{
    return !failed_ && !consumed_ && pending_.empty() && cursor_ == snapshot_.nodes.size() &&
           post_cursor_ == post_order_.size();
}

std::size_t RenderTreeBuildWork::CompletedWork() const noexcept
{
    return completed_;
}

bool RenderTreeBuildWork::Advance(std::size_t budget,
                                  std::chrono::steady_clock::time_point deadline)
{
    if (failed_ || consumed_) {
        throw std::logic_error("Unavailable render tree preparation");
    }
    try {
        while (!Ready() && budget && std::chrono::steady_clock::now() < deadline) {
            if (!pending_.empty()) {
                auto &visit = pending_.back();
                const auto &node = snapshot_.Get(visit.id);
                if (visit.child == node.children.size()) {
                    post_order_.push_back(visit.id.index);
                    pending_.pop_back();
                } else {
                    const auto child = node.children[visit.child++];
                    visible_.at(child.index) =
                        visible_[node.id.index] && snapshot_.Get(child).style.visible;
                    if (pending_.size() >= 256) {
                        throw std::invalid_argument("Render visibility depth exceeds 256");
                    }
                    pending_.push_back({child});
                }
            } else if (cursor_ < snapshot_.nodes.size()) {
                const auto &source = snapshot_.nodes[cursor_++];
                tree_.nodes.push_back(
                    BuildRenderNode(snapshot_, source, previous_, visible_[source.id.index]));
            } else {
                const std::uint32_t idx = post_order_[post_cursor_++];
                auto &built = tree_.nodes[idx];
                bool floating_sub = built.floating && built.visible;
                for (const auto child : built.children) {
                    floating_sub |= tree_.nodes[child.index].has_floating_subtree;
                }
                built.has_floating_subtree = floating_sub;
                built.subtree_revision = ComputeSubtreeRevision(tree_, built);
            }
            --budget;
            ++completed_;
        }
    } catch (...) {
        failed_ = true;
        throw;
    }
    return Ready();
}

RenderTree RenderTreeBuildWork::Take()
{
    if (!Ready()) {
        throw std::logic_error("Render tree is not ready");
    }
    consumed_ = true;
    return std::move(tree_);
}

RenderTree RenderTreeBuilder::Build(const SceneSnapshot &snapshot, const RenderTree *previous)
{
    RenderTreeBuildWork work(snapshot, previous);
    while (!work.Advance(1024, std::chrono::steady_clock::time_point::max())) {
    }
    return work.Take();
}
} // namespace prism::runtime
