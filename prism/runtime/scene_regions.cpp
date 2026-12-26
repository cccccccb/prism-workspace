#include "scene_contour_p.hpp"
#include "scene_p.hpp"
#include "surface_effect_geometry_p.hpp"

#include <algorithm>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace prism::runtime {
namespace {
using RoundedShape = contracts::SurfaceInputRegion;
using Shape = SceneRegionShape;
using Rect = contracts::LogicalRect;

void AppendInputRegion(RoundedShape shape, std::vector<RoundedShape> &output)
{
    if (output.size() == 65536) {
        throw std::length_error("Surface input region limit is 65536 rectangles");
    }
    output.push_back(shape);
}

void AppendInputMask(const std::vector<Rect> &mask, std::vector<RoundedShape> &output)
{
    if (mask.size() > 65536 - output.size()) {
        throw std::length_error("Surface input region limit is 65536 rectangles");
    }
    for (const auto &rect : mask) {
        output.push_back({rect, 0});
    }
}

void AppendUniqueShape(const Shape &shape, std::vector<Shape> &shapes)
{
    for (const auto &existing : shapes) {
        if (SameSurfaceRegionShape(shape, existing)) {
            return;
        }
    }
    shapes.push_back(shape);
}

template <typename TrackMap>
double SampleAnimatedNumber(const PropertyValue &effective, const TrackMap *tracks,
                            std::uint32_t node_index, DslProperty prop, double fallback) noexcept
{
    double val = fallback;
    if (const auto *n = std::get_if<double>(&effective)) {
        val = *n;
    }
    if (tracks) {
        if (const auto it = tracks->find({node_index, prop}); it != tracks->end()) {
            if (const auto *an = std::get_if<double>(&it->second->presented)) {
                val = *an;
            }
        }
    }
    return val;
}
} // namespace

SceneRegionShape Scene::RegionShape(const Node &node, const SceneRegionPlacement *placement) const
{
    if ((node.Content().contour_source || node.Content().contour_recipe) &&
        !node.Content().contour) {
        throw std::logic_error("Contour regions require prepared visible geometry");
    }
    auto bounds = node.layout.bounds;
    if (animation_state_ && !node.Content().contour_source && !node.Content().contour_recipe) {
        animation_state_->ApplyFlipToRegionShape(*this, node, bounds);
    }
    Shape result{contracts::NormalizeRoundedRegion({bounds, node.Content().style.radius}),
                 node.Content().contour};
    if (!placement) {
        return result;
    }

    for (const Node *current = &node; current && Parent(*current); current = Parent(*current)) {
        if (Parent(*current)->id != placement->scroll_root) {
            continue;
        }
        if (current->Content().kind != Kind::Visual) {
            result.rounded.bounds.y += placement->delta;
            if (node.Content().contour_source) {
                result.contour = placement->contours.at(node.id.index);
            }
        }
        break;
    }
    return result;
}

void Scene::CollectSurfaceEffects(const Node &node, std::vector<Shape> &clips,
                                  std::vector<contracts::SurfaceEffectRegion> &result,
                                  const SceneRegionPlacement *placement) const
{
    if (node.Content().kind == Kind::Visual || !IsVisible(node) || node.layout.bounds.width <= 0 ||
        node.layout.bounds.height <= 0 ||
        (HasPopupSurfacePresentation() && node.id == NativeSurfaceRoot()) ||
        (placement && placement->close_popup && IsPopupKind(node.Content().kind))) {
        return;
    }
    const bool clipped = IsFloatingKind(node.Content().kind) ||
                         node.Content().kind == Kind::ScrollView ||
                         node.Content().style.ClipsContent();
    if (clipped) {
        clips.push_back(RegionShape(node, placement));
    }
    if (node.Content().style.backdrop_blur > 0) {
        std::optional<Shape> shape = RegionShape(node, placement);
        for (const auto &clip : clips) {
            shape = IntersectSurfaceEffectShapes(*shape, clip);
            if (!shape) {
                break;
            }
        }
        if (shape) {
            contracts::SurfaceEffectRegion effect{shape->Bounds(),
                                                  shape->contour ? 0 : shape->rounded.corner_radius,
                                                  node.Content().style.backdrop_blur};
            if (shape->contour) {
                effect.contour = *shape->contour;
            }
            ValidatePreparedSurfaceEffect(effect);

            result.push_back(std::move(effect));
        }
    }
    for (const auto &child : Children(node)) {
        CollectSurfaceEffects(*child, clips, result, placement);
    }
    if (clipped) {
        clips.pop_back();
    }
}

void Scene::AddInputRegion(const Shape &shape, const std::vector<Shape> &clips,
                           std::vector<RoundedShape> &output) const
{
    auto bounds = shape.Bounds();
    double radius = shape.rounded.corner_radius;
    bool identical = true;
    bool rectangular = radius == 0;
    bool has_contour = static_cast<bool>(shape.contour);
    for (const auto &clip : clips) {
        bounds = IntersectSurfaceRegionBounds(bounds, clip.Bounds());
        identical = identical && shape.rounded.bounds == clip.rounded.bounds;
        rectangular = rectangular && clip.rounded.corner_radius == 0;
        radius = std::max(radius, clip.rounded.corner_radius);
        has_contour = has_contour || static_cast<bool>(clip.contour);
    }
    if (!has_contour && (bounds.width <= 0 || bounds.height <= 0)) {
        return;
    }
    if (!has_contour) {
        if (clips.empty() || identical || rectangular) {
            AppendInputRegion({bounds, rectangular ? 0 : radius}, output);
            return;
        }

        std::vector<RoundedShape> intersection;
        intersection.reserve(clips.size() + 1);
        for (const auto &clip : clips) {
            intersection.push_back(clip.rounded);
        }
        intersection.push_back(shape.rounded);
        AppendInputMask(contracts::RasterizeRoundedIntersection(intersection), output);
        return;
    }

    std::vector<Shape> intersection;
    intersection.reserve(clips.size() + 1);
    AppendUniqueShape(shape, intersection);
    for (const auto &clip : clips) {
        AppendUniqueShape(clip, intersection);
    }
    std::vector<contracts::Contour> contours;
    std::vector<RoundedShape> rounded;
    for (const auto &item : intersection) {
        if (item.contour) {
            contours.push_back(*item.contour);
        } else {
            rounded.push_back(item.rounded);
        }
    }

    const Rect viewport{0, 0, viewport_.width, viewport_.height};
    AppendInputMask(contracts::RasterizeContourIntersection(contours, viewport, rounded), output);
}

void Scene::CollectInputRegions(const Node &node, std::vector<Shape> &clips,
                                std::vector<RoundedShape> &output,
                                const SceneRegionPlacement *placement) const
{
    if (node.Content().kind == Kind::Visual || node.Content().kind == Kind::Tooltip ||
        !IsVisible(node) || node.layout.bounds.width <= 0 || node.layout.bounds.height <= 0 ||
        (HasPopupSurfacePresentation() && node.id == NativeSurfaceRoot()) ||
        (placement && placement->close_popup && IsPopupKind(node.Content().kind))) {
        return;
    }
    const bool clipped = IsFloatingKind(node.Content().kind) ||
                         node.Content().kind == Kind::ScrollView ||
                         node.Content().style.ClipsContent();
    if (clipped) {
        clips.push_back(RegionShape(node, placement));
    }
    const bool popup_open = (!placement || !placement->close_popup) && PopupToken();
    const bool material =
        (&node == root_ && (popup_open || OwnerModalToken())) || IsPopupKind(node.Content().kind) ||
        node.Content().kind == Kind::ScrollView || IsInteractionOwner(node.Content().kind) ||
        node.Content().style.input_shape == InputShapeMode::Bounds ||
        node.Content().style.background.a || node.Content().style.backdrop_blur > 0 ||
        !node.Content().action.empty() || node.Content().kind == Kind::Image;
    if (material) {
        AddInputRegion(RegionShape(node, placement), clips, output);
    }
    // A material clip already covers all visible descendants. A visible
    // overflow child can extend the union beyond its parent's region.
    if (!(material && clipped)) {
        for (const auto &child : Children(node)) {
            CollectInputRegions(*child, clips, output, placement);
        }
    }
    if (clipped) {
        clips.pop_back();
    }
}

std::vector<contracts::SurfaceInputRegion>
Scene::PrepareScrolledRegions(const SceneRegionPlacement &placement) const
{
    std::vector<contracts::SurfaceEffectRegion> effects;
    std::vector<Shape> effect_clips{{{{0, 0, viewport_.width, viewport_.height}, 0}, {}}};
    CollectSurfaceEffects(*root_, effect_clips, effects, &placement);
    if (effects.size() > 8) {
        throw std::length_error("Surface effect region limit is 8");
    }

    std::vector<RoundedShape> input;
    std::vector<Shape> input_clips;
    CollectInputRegions(*root_, input_clips, input, &placement);
    return input;
}

std::vector<contracts::SurfaceEffectRegion> Scene::SurfaceEffects() const
{
    std::vector<contracts::SurfaceEffectRegion> result;
    std::vector<Shape> clips{{{{0, 0, viewport_.width, viewport_.height}, 0}, {}}};

    if (root_) {
        CollectSurfaceEffects(*root_, clips, result);
    }
    if (result.size() > 8) {
        throw std::length_error("Surface effect region limit is 8");
    }
    return result;
}

std::vector<contracts::SurfaceAnchorExport> Scene::SurfaceAnchors() const
{
    std::vector<contracts::SurfaceAnchorExport> result;
    if (!root_) {
        return result;
    }

    std::vector<const Node *> stack;
    stack.push_back(root_);
    while (!stack.empty()) {
        const Node *node = stack.back();
        stack.pop_back();
        if (!node || !IsVisible(*node) ||
            (HasPopupSurfacePresentation() && node->id == NativeSurfaceRoot())) {
            continue;
        }

        const auto &content = node->Content();
        if (!content.surface_anchor.empty() && node->layout.bounds.width > 0.0 &&
            node->layout.bounds.height > 0.0) {
            auto bounds = node->layout.bounds;
            if (animation_state_) {
                animation_state_->ApplyFlipToRegionShape(*this, *node, bounds);
            }

            double tx = 0.0;
            double ty = 0.0;
            double sx = 1.0;
            double sy = 1.0;
            double ox = 0.5;
            double oy = 0.5;
            if (content.kind == Kind::Visual) {
                const auto *tracks = animation_state_ ? &animation_state_->tracks : nullptr;
                const std::uint32_t idx = node->id.index;
                tx = SampleAnimatedNumber(EffectiveProperty(*node, DslProperty::TranslateX), tracks,
                                          idx, DslProperty::TranslateX,
                                          content.presentation.translate_x);
                ty = SampleAnimatedNumber(EffectiveProperty(*node, DslProperty::TranslateY), tracks,
                                          idx, DslProperty::TranslateY,
                                          content.presentation.translate_y);
                sx = SampleAnimatedNumber(EffectiveProperty(*node, DslProperty::ScaleX), tracks,
                                          idx, DslProperty::ScaleX, content.presentation.scale_x);
                sy = SampleAnimatedNumber(EffectiveProperty(*node, DslProperty::ScaleY), tracks,
                                          idx, DslProperty::ScaleY, content.presentation.scale_y);
                ox = SampleAnimatedNumber(EffectiveProperty(*node, DslProperty::OriginX), tracks,
                                          idx, DslProperty::OriginX, content.presentation.origin_x);
                oy = SampleAnimatedNumber(EffectiveProperty(*node, DslProperty::OriginY), tracks,
                                          idx, DslProperty::OriginY, content.presentation.origin_y);
                if (animation_state_) {
                    if (const auto ov = animation_state_->reactive_overrides.find(node->id.index);
                        ov != animation_state_->reactive_overrides.end()) {
                        for (std::uint8_t i = 0; i < ov->second.prop_count; ++i) {
                            const double v = ov->second.props[i].second;
                            switch (ov->second.props[i].first) {
                            case DslProperty::ScaleX:
                                sx *= v;
                                break;
                            case DslProperty::ScaleY:
                                sy *= v;
                                break;
                            case DslProperty::TranslateX:
                                tx += v;
                                break;
                            case DslProperty::TranslateY:
                                ty += v;
                                break;
                            case DslProperty::OriginX:
                                ox = v;
                                break;
                            case DslProperty::OriginY:
                                oy = v;
                                break;
                            default:
                                break;
                            }
                        }
                    }
                }
            }

            if (sx > 0.0 && sy > 0.0 && std::isfinite(tx) && std::isfinite(ty) &&
                std::isfinite(sx) && std::isfinite(sy)) {
                const double pivot_x = bounds.x + (bounds.width * ox);
                const double pivot_y = bounds.y + (bounds.height * oy);
                bounds.width *= sx;
                bounds.height *= sy;
                bounds.x = pivot_x - (bounds.width * ox) + tx;
                bounds.y = pivot_y - (bounds.height * oy) + ty;
            }

            const double radius =
                std::clamp(content.style.radius * std::max(0.0, std::min(sx, sy)), 0.0, 256.0);
            result.push_back({content.surface_anchor, bounds, radius});
            if (result.size() >= contracts::kMaxSurfaceAnchors) {
                break;
            }
        }

        const auto kids = Children(*node);
        for (auto it = kids.rbegin(); it != kids.rend(); ++it) {
            stack.push_back(*it);
        }
    }
    return result;
}

const std::vector<contracts::SurfaceInputRegion> &Scene::InputRegions() const
{
    if (!input_dirty_) {
        return input_regions_;
    }

    std::vector<RoundedShape> prepared;
    std::vector<Shape> clips;
    if (root_) {
        CollectInputRegions(*root_, clips, prepared);
    }

    input_regions_.swap(prepared);
    input_dirty_ = false;
    return input_regions_;
}

} // namespace prism::runtime
