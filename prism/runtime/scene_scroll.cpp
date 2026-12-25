#include "prism/runtime/scene_snapshot.hpp"
#include "scene_contour_p.hpp"
#include "scene_p.hpp"

#include <stdexcept>

namespace prism::runtime {
void Scene::ValidateScrollTree(const Node &node) const
{
    ValidateScrollNode(node);
    for (const auto &child : Children(node)) {
        ValidateScrollTree(*child);
    }
}

void Scene::ValidateScrollNode(const Node &node) const
{
    if (node.Content().scroll_part != ScrollPart::None &&
        (node.Content().kind != Kind::Visual || !Parent(node) ||
         Parent(node)->Content().kind != Kind::ScrollView || !Children(node).empty() ||
         node.Content().style.width <= 0 || node.Content().slider_part != SliderPart::None)) {
        throw std::invalid_argument("Scroll part requires a direct leaf Visual with a width");
    }
    for (const auto &binding : node.Content().descriptor->bindings) {
        if (binding.target == DslProperty::ScrollPart) {
            throw std::invalid_argument("Scroll part identity cannot be bound");
        }
    }
    for (const auto &ref : node.Content().authored.ThemeRefs()) {
        if (ref.target == DslProperty::ScrollPart) {
            throw std::invalid_argument("Scroll part identity cannot come from a theme");
        }
    }
    if (node.Content().kind == Kind::ScrollView) {
        if (!node.Content().action.empty() || node.Content().style.padding != 0 ||
            node.Content().style.padding_x > 0 || node.Content().style.padding_y > 0 ||
            !node.Content().region.empty()) {
            throw std::invalid_argument("ScrollView padding belongs to its content");
        }
        unsigned contents = 0;
        std::set<ScrollPart> parts;
        for (const auto &child : Children(node)) {
            if (child->Content().kind == Kind::Visual) {
                if (child->Content().scroll_part == ScrollPart::None ||
                    !parts.insert(child->Content().scroll_part).second) {
                    throw std::invalid_argument("ScrollView has invalid or duplicate parts");
                }
            } else {
                ++contents;
            }
        }
        if (contents != 1) {
            throw std::invalid_argument("ScrollView requires exactly one flow content child");
        }
        for (const auto *parent = Parent(node); parent; parent = Parent(*parent)) {
            if (parent->Content().kind == Kind::Visual) {
                throw std::invalid_argument("ScrollView cannot be decorative");
            }
        }
    }
}

std::optional<ScrollMetrics> Scene::ScrollInfo(contracts::NodeId id) const
{
    if (auto local = PopupScrollInfo(id)) {
        return local;
    }
    const auto *node = Find(id);
    if (!node || node->Content().kind != Kind::ScrollView) {
        return std::nullopt;
    }
    return ScrollMetrics{
        node->layout.scroll_offset,
        std::max(0.0, node->layout.scroll_content_height - node->layout.bounds.height),
        node->layout.bounds.height, node->layout.scroll_content_height};
}

bool Scene::DescendantOf(const Node *node, const Node &parent) const noexcept
{
    for (node = node ? Find(node->id) : nullptr; node; node = Parent(*node)) {
        if (node->id == parent.id) {
            return true;
        }
    }
    return false;
}

void Scene::TranslateScrolledTree(Node &node, double delta) noexcept
{
    node.layout.bounds.y += delta;
    for (auto *child : MutableChildren(node)) {
        TranslateScrolledTree(*child, delta);
    }
}

void Scene::PrepareScrolledContours(const Node &node, SceneRegionPlacement &placement) const
{
    if (node.Content().contour_source && IsVisible(node) && node.layout.bounds.width > 0 &&
        node.layout.bounds.height > 0) {
        placement.contours.emplace(
            node.id.index,
            PlaceSceneContour(*node.Content().contour_source,
                              {node.layout.bounds.x, node.layout.bounds.y + placement.delta},
                              node.Content().contour));
    }
    for (auto *child : Children(node)) {
        PrepareScrolledContours(*child, placement);
    }
}

bool Scene::ScrollTo(contracts::NodeId id, double offset)
{
    if (PopupScrollInfo(id)) {
        return ScrollPopupTo(id, offset);
    }
    auto *node = EditNode(id);
    if (!node || node->Content().kind != Kind::ScrollView || !std::isfinite(offset) ||
        Has(dirty_, Dirty::Layout)) {
        return false;
    }
    const double next =
        std::clamp(offset, 0.0,
                   std::max(0.0, node->layout.scroll_content_height - node->layout.bounds.height));
    if (next == node->layout.scroll_offset) {
        return false;
    }
    const double delta = node->layout.scroll_offset - next;
    const auto *popup = Find(active_popup_);
    SceneRegionPlacement placement;
    placement.scroll_root = node->id;
    placement.delta = delta;
    placement.close_popup = popup && DescendantOf(Find(popup->runtime.popup_anchor), *node);
    std::vector<contracts::SurfaceInputRegion> prepared_input;
    try {
        for (auto *child : Children(*node)) {
            if (child->Content().kind != Kind::Visual) {
                PrepareScrolledContours(*child, placement);
            }
        }
        prepared_input = PrepareScrolledRegions(placement);
        // Detach prospective contour writes before publishing any geometry.
        // Failure leaves the current input regions and scroll position intact.
        for (const auto &[index, contour] : placement.contours) {
            (void)contour;
            (void)EditNode(nodes_[index]->id)->EditContent();
        }
        PrepareInputGeometry();
        if (placement.close_popup) {
            input_state_->active.reserve(input_state_->active.size() +
                                         input_state_->pointers.size() + 1);
            input_state_->focus.reserve(input_state_->focus.size() + 1);
        }
    } catch (const std::exception &) {
        return false;
    }

    // The whole prospective geometry is valid. Install its prepared mask before
    // input/popup reconciliation so any later policy invalidation stays dirty.
    input_regions_.swap(prepared_input);
    input_dirty_ = false;
    if (placement.close_popup) {
        ClosePopup(PopupCloseReason::Unavailable);
    }
    for (auto *child : MutableChildren(*node)) {
        if (child->Content().kind != Kind::Visual) {
            CancelScrolledInput(*child);
            TranslateScrolledTree(*child, delta);
        }
    }
    for (auto &[index, contour] : placement.contours) {
        EditNode(nodes_[index]->id)->EditContent().contour = std::move(contour);
    }
    node->layout.scroll_offset = next;
    if (animation_state_ && has_motion_nodes_) {
        (void)animation_state_->SyncReactiveBehaviors(*this, AnimationNowNs());
    }
    ++node->revision;
    ++transaction_revision_;
    input_snapshot_dirty_ = true;
    hit_geometry_dirty_ = true;
    Invalidate(Dirty::Paint | Dirty::Composite);
    RefreshInputGeometry();
    return true;
}

bool Scene::CurrentScrollGeometry(const Node &node, const InputSnapshot &snapshot) const
{
    for (const auto *parent = Parent(node); parent; parent = Parent(*parent)) {
        if (parent->Content().kind == Kind::ScrollView) {
            const auto *item = snapshot.Find(parent->id);
            const auto local =
                IsPopupInputSnapshot(&snapshot) ? PopupScrollInfo(parent->id) : std::nullopt;
            const double current = local ? local->offset : parent->layout.scroll_offset;
            if (!item || item->scroll_offset != current) {
                return false;
            }
        }
    }
    return true;
}

void Scene::ApplyScrollVisualsNode(SceneSnapshot &snapshot, const Node *node) const
{
    if (!node || node->Content().kind != Kind::ScrollView || !IsVisible(*node)) {
        return;
    }
    const auto &scroll = snapshot.Get(node->id);
    if (!scroll.style.visible) {
        return;
    }
    const double maximum = std::max(0.0, scroll.scroll_content_height - scroll.bounds.height);
    for (const auto &child : Children(*node)) {
        if (child->Content().kind != Kind::Visual) {
            continue;
        }
        auto &part = snapshot.Get(child->id);
        part.style.visible = part.style.visible && maximum > 0;
        const double inset = child->Content().style.inset;
        const double track = std::max(0.0, scroll.bounds.height - 2 * inset);
        double height = track;
        double y = scroll.bounds.y + inset;
        if (child->Content().scroll_part == ScrollPart::Thumb && maximum > 0) {
            height = std::min(
                track, std::max(child->Content().style.height,
                                track * scroll.bounds.height / scroll.scroll_content_height));
            y += (track - height) * scroll.scroll_offset / maximum;
        }
        const double width = std::min(child->Content().style.width, scroll.bounds.width);
        part.bounds = {scroll.bounds.x + std::max(0.0, scroll.bounds.width - inset - width), y,
                       width, height};
    }
}

void Scene::ApplyScrollVisuals(SceneSnapshot &snapshot) const
{
    for (const auto *node : nodes_) {
        ApplyScrollVisualsNode(snapshot, node);
    }
}
} // namespace prism::runtime
