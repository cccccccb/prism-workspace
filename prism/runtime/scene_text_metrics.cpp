#include "prism/runtime/layout_engine.hpp"
#include "scene_p.hpp"
#include <stdexcept>

namespace prism::runtime {
std::optional<TextLayoutInfo> Scene::TextLayoutInRegion(std::string_view region) const
{
    const auto *node = Find(RegionId(region));
    if (!node || node->Content().kind != Kind::Box || !IsVisible(*node) ||
        node->Children().size() != 1 || node->Children().front()->Content().kind != Kind::Text) {
        return std::nullopt;
    }

    const auto height = node->Parent() && node->Parent()->Content().kind == Kind::ScrollView
                            ? node->Parent()->layout.bounds.height
                            : node->layout.bounds.height;
    return TextLayoutInfo{node->layout.bounds.width, height,
                          node->Children().front()->Content().style.font_size};
}

void Scene::ApplyResolvedLayout(const SceneSnapshot &snapshot)
{
    for (const auto &item : snapshot.nodes) {
        if (auto *node = Find(item.id)) {
            node->layout.bounds = item.bounds;
            node->layout.scroll_offset = item.scroll_offset;
            node->layout.scroll_content_height = item.scroll_content_height;
            node->layout.SetShape(item.shaped);
        }
    }
    ++layout_count_;
    input_dirty_ = true;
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
} // namespace prism::runtime
