#include "prism/runtime/layout_engine.hpp"
#include "scene_p.hpp"
#include <stdexcept>

namespace prism::runtime {
std::optional<TextLayoutInfo> Scene::TextLayoutInRegion(std::string_view region) const
{
    const auto *node = Find(RegionId(region));
    if (!node || node->Content().kind != Kind::Card || !IsVisible(*node) ||
        Children(*node).size() != 1 || Children(*node).front()->Content().kind != Kind::Text) {
        return std::nullopt;
    }

    const auto height = Parent(*node) && Parent(*node)->Content().kind == Kind::ScrollView
                            ? Parent(*node)->layout.bounds.height
                            : node->layout.bounds.height;
    return TextLayoutInfo{node->layout.bounds.width, height,
                          Children(*node).front()->Content().style.font_size};
}

void Scene::ApplyResolvedLayout(const SceneSnapshot &snapshot)
{
    for (const auto &item : snapshot.nodes) {
        ApplyResolvedLayoutNode(item);
    }
    ++layout_count_;
    input_dirty_ = true;
}

void Scene::ApplyResolvedLayoutNode(const SnapshotNode &item)
{
    const auto *view = Find(item.id);
    if (!view) {
        return;
    }
    const bool shape_changed = view->layout.Shape() != item.shaped;
    const bool shape_dirty = view->layout.ShapeDirty();
    if (view->layout.bounds == item.bounds && view->layout.measured_size == item.intrinsic_size &&
        view->layout.scroll_offset == item.scroll_offset &&
        view->layout.scroll_content_height == item.scroll_content_height && !shape_changed &&
        !shape_dirty) {
        return;
    }

    auto *node = EditNode(item.id);
    if (shape_changed) {
        node->layout.SetShape(item.shaped);
    } else if (shape_dirty) {
        node->layout.ClearShapeDirty();
    }
    node->layout.bounds = item.bounds;
    node->layout.measured_size = item.intrinsic_size;
    node->layout.scroll_offset = item.scroll_offset;
    node->layout.scroll_content_height = item.scroll_content_height;
}

void Scene::ResolveLayout()
{
    ReconcileOwnerModal();
    ReconcilePopup();
    ResolveInteractionStyles();
    if (!root_ || !scene_detail::ValidSize(viewport_)) {
        throw std::logic_error("Measurement requires a valid Scene viewport");
    }
    if (!Has(dirty_, Dirty::Layout)) {
        return;
    }

    if (hit_geometry_dirty_) {
        PrepareInputGeometry();
    }
    auto snapshot = CaptureSnapshot(SnapshotMode::ForLayout);
    LayoutEngine::Compute(snapshot, viewport_, shaper_);
    ApplyResolvedLayout(snapshot);
    dirty_ =
        static_cast<Dirty>(static_cast<unsigned>(dirty_) & ~static_cast<unsigned>(Dirty::Layout)) |
        Dirty::Paint;
}

contracts::LogicalSize Scene::MeasureContentSize(contracts::LogicalSize min_size,
                                                 contracts::LogicalSize max_size) const
{
    if (!root_) {
        return {std::max(1.0, min_size.width), std::max(1.0, min_size.height)};
    }
    auto snapshot = CaptureSnapshot(SnapshotMode::ForLayout);
    return LayoutEngine::MeasureContent(snapshot, min_size, max_size, shaper_);
}
} // namespace prism::runtime
