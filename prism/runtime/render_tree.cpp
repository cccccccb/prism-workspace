#include "prism/runtime/render_tree.hpp"
#include "prism/contracts/rounded_region.hpp"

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
RenderNode BuildRenderNode(const SceneSnapshot &snapshot, const SnapshotNode &source,
                           const RenderTree *previous, bool visible)
{
    const RenderNode *old = nullptr;
    if (previous && source.id.index < previous->nodes.size() &&
        previous->nodes[source.id.index].id == source.id) {
        old = &previous->nodes[source.id.index];
    }
    if (old && old->source_revision == source.revision && SameBounds(old->bounds, source.bounds) &&
        old->children == source.children && old->visible == visible &&
        old->presentation == source.presentation &&
        old->backdrop_blur == source.style.backdrop_blur &&
        SameContour(old->contour, source.contour)) {
        auto node = *old;
        node.contour = source.contour;
        return node;
    }
    const auto radius =
        source.contour
            ? 0
            : contracts::NormalizeRoundedRegion({source.bounds, source.style.radius}).corner_radius;
    RenderNode node;
    node.id = source.id;
    node.bounds = source.bounds;
    node.contour = source.contour;
    node.visible = visible;
    node.clip = source.style.ClipsContent() || IsFloatingKind(source.kind) ||
                source.kind == Kind::ScrollView || source.kind == Kind::TextField ||
                source.kind == Kind::TextArea;
    node.clip_radius = radius;
    node.presentation_scope =
        source.presentation_scope_override.value_or(source.kind == Kind::Visual);
    node.backdrop_blur = source.style.backdrop_blur;
    if (source.cache_boundary && source.style.backdrop_blur <= 0 && visible &&
        source.bounds.width > 0 && source.bounds.height > 0) {
        node.cache_local_ink = source.bounds;
    }
    node.presentation = source.presentation;
    node.children = source.children;
    node.source_revision = source.revision;
    node.render_generation = old ? old->render_generation + 1 : 1;

    if (!node.visible) {
        return node;
    }
    std::vector<Visual> visuals;
    if (source.style.shadow_color.a && source.style.shadow_blur > 0) {
        visuals.emplace_back(ShadowVisual{radius, source.style.shadow_blur, source.style.shadow_y,
                                          source.style.shadow_color, false});
    }
    if (source.style.background.a || source.kind == Kind::Visual) {
        if (radius > 0) {
            visuals.emplace_back(RoundedRectVisual{radius, source.style.background});
        } else {
            visuals.emplace_back(RectVisual{source.style.background});
        }
    }
    if (!IsFloatingKind(source.kind) && !IsInteractionOwner(source.kind) &&
        source.interaction.hovered && snapshot.controls.hover.a) {
        visuals.emplace_back(RoundedRectVisual{radius, snapshot.controls.hover});
    }
    if (source.style.inner_shadow_color.a && source.style.inner_shadow_blur > 0) {
        visuals.emplace_back(ShadowVisual{radius, source.style.inner_shadow_blur,
                                          source.style.inner_shadow_y,
                                          source.style.inner_shadow_color, true});
    }
    if (source.style.border_width > 0 && source.style.border_color.a) {
        visuals.emplace_back(
            BorderVisual{radius, source.style.border_width, source.style.border_color});
    }
    if (!IsFloatingKind(source.kind) && !IsInteractionOwner(source.kind) &&
        source.interaction.focusVisible && snapshot.controls.focus_width > 0 &&
        snapshot.controls.focus.a) {
        visuals.emplace_back(
            BorderVisual{radius, snapshot.controls.focus_width, snapshot.controls.focus});
    }

    const bool editor = source.kind == Kind::TextField || source.kind == Kind::TextArea;
    if (editor) {
        auto selection = source.style.foreground;
        selection.a = 55;
        visuals.emplace_back(TextSelectionVisual{source.text_selection, selection});
        if (source.interaction.focused) {
            visuals.emplace_back(TextSelectionVisual{{source.text_caret}, source.style.foreground});
        }
    }
    if ((source.kind == Kind::Text || editor) && !source.shaped.glyphs.empty()) {
        visuals.emplace_back(
            TextVisual{source.shaped, source.style.font_size, source.style.foreground});
    }
    if (source.kind == Kind::Image && source.image_ready) {
        visuals.emplace_back(ImageVisual{source.image, source.style.image_fit});
    }
    if ((source.kind == Kind::Icon || source.kind == Kind::IconButton) && !source.icon.empty()) {
        constexpr std::string_view names[] = {
            "grid",           "music",       "settings",     "folder",    "terminal",
            "play",           "pause",       "previous",     "next",      "volume",
            "wifi",           "battery",     "search",       "sun",       "moon",
            "power",          "check",       "chevron",      "refresh",   "cpu",
            "memory",         "heart",       "layers",       "rectangle", "drop",
            "wifi-off",       "error",       "fullscreen",   "restore",   "split-horizontal",
            "split-vertical", "document",    "document-add", "save",      "close",
            "arrow-left",     "arrow-right", "trash",        "info",      "monitor",
            "brush",          "activity",    "clock",        "repeat",    "heart-outline",
            "sparkle",        "camera",      "sliders",      "swap",      "layout-bsp",
            "layout-columns"};
        const auto it = std::find(std::begin(names), std::end(names), source.icon);
        if (it != std::end(names)) {
            visuals.emplace_back(
                IconVisual{static_cast<contracts::VectorIcon>(it - std::begin(names)),
                           source.style.foreground, source.style.padding});
        }
    }
    if (source.kind == Kind::Progress) {
        visuals.emplace_back(ProgressVisual{source.value, radius, source.style.foreground});
    }
    if (source.kind == Kind::Toggle) {
        visuals.emplace_back(
            ToggleVisual{source.checked, source.style.foreground, snapshot.controls});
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
