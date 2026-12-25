#include "prism/runtime/layout_engine.hpp"
#include "layout_reflow_p.hpp"
#include "prism/contracts/rounded_region.hpp"
#include "prism/runtime/control_registry.hpp"
#include "prism/runtime/popup.hpp"
#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>
#include <stdexcept>
#include <vector>

namespace prism::runtime {
namespace {
using Size = contracts::LogicalSize;
using Rect = contracts::LogicalRect;

double PadX(const Style &s)
{
    return s.padding_x < 0 ? s.padding : s.padding_x;
}

double PadY(const Style &s)
{
    return s.padding_y < 0 ? s.padding : s.padding_y;
}

Size MeasureNode(SceneSnapshot &snapshot, contracts::NodeId id, const ShapeText &shaper,
                 Size natural, std::size_t visible_count)
{
    auto &node = snapshot.Get(id);
    if (!node.style.visible) {
        return {};
    }

    const auto &behavior = ControlRegistry::Global().BehaviorFor(node.kind);
    if (behavior.measure) {
        MeasureContext ctx{snapshot, shaper, natural, visible_count};
        natural = behavior.measure(ctx, node);
    }
    if (node.kind == Kind::Text) {
        node.has_width_dependent_text = node.style.NeedsWidthReflow();
    }

    natural.width += 2 * PadX(node.style);
    natural.height += 2 * PadY(node.style);
    if (node.style.width > 0) {
        natural.width = node.style.width;
    } else {
        natural.width = node.style.ClampWidth(natural.width);
    }
    if (node.style.height > 0) {
        natural.height = node.style.height;
    } else {
        natural.height = node.style.ClampHeight(natural.height);
    }
    node.intrinsic_size = natural;
    return natural;
}

bool MeasureLeaf(const SnapshotNode &node)
{
    if (node.kind == Kind::Image) {
        return node.image_ready;
    }
    return ControlRegistry::Global().BehaviorFor(node.kind).is_leaf_measure;
}

struct MeasureFrame {
    contracts::NodeId id;
    std::size_t cursor{}, visible_count{};
    Size natural{};
};

bool MeasureStep(SceneSnapshot &snapshot, std::deque<MeasureFrame> &stack, const ShapeText &shaper)
{
    auto &frame = stack.back();
    const auto &node = snapshot.Get(frame.id);
    if (node.style.visible && !MeasureLeaf(node) && frame.cursor < node.children.size()) {
        const auto child = node.children[frame.cursor++];
        if (snapshot.Get(child).style.visible && !IsFloatingKind(snapshot.Get(child).kind)) {
            snapshot.Get(child).has_width_dependent_text = false;
            stack.push_back({child});
        }
        return false;
    }

    auto size = MeasureNode(snapshot, frame.id, shaper, frame.natural, frame.visible_count);
    const double axis_scale = node.axis_layout_scale;
    const bool child_reflows = node.has_width_dependent_text;
    const auto inset = node.style.inset * 2;
    stack.pop_back();
    if (stack.empty()) {
        return true;
    }
    auto &parent = stack.back();
    auto &parent_node = snapshot.Get(parent.id);
    if (child_reflows) {
        parent_node.has_width_dependent_text = true;
    }
    const auto role = ui::MetaOf(parent_node.kind).layout_role;
    ++parent.visible_count;
    if (role == ui::LayoutRole::Row) {
        parent.natural.width += size.width * axis_scale + inset;
        parent.natural.height = std::max(parent.natural.height, size.height + inset);
    } else if (role == ui::LayoutRole::Column) {
        parent.natural.height += size.height * axis_scale + inset;
        parent.natural.width = std::max(parent.natural.width, size.width + inset);
    } else if (role == ui::LayoutRole::Grid) {
        parent.natural.height += size.height + inset;
        parent.natural.width = std::max(parent.natural.width, size.width + inset);
    } else {
        parent.natural.width = std::max(parent.natural.width, size.width + inset);
        parent.natural.height = std::max(parent.natural.height, size.height + inset);
    }
    return false;
}

struct PlaceJob {
    contracts::NodeId id;
    Rect bounds;
};

void PlaceNode(SceneSnapshot &snapshot, contracts::NodeId id, Rect bounds, const ShapeText &shaper,
               std::deque<PlaceJob> &pending)
{
    auto &node = snapshot.Get(id);
    if (!node.style.visible) {
        return;
    }
    node.bounds = bounds;
    const auto &behavior = ControlRegistry::Global().BehaviorFor(node.kind);
    if (!behavior.layout_children) {
        return;
    }

    std::vector<contracts::NodeId> children;
    children.reserve(node.children.size());
    for (auto child : node.children) {
        if (snapshot.Get(child).style.visible && !IsFloatingKind(snapshot.Get(child).kind)) {
            children.push_back(child);
        }
    }

    const double px = PadX(node.style);
    const double py = PadY(node.style);
    const Rect inner{bounds.x + px, bounds.y + py, std::max(0.0, bounds.width - 2 * px),
                     std::max(0.0, bounds.height - 2 * py)};

    std::vector<LayoutPlacement> placements;
    placements.reserve(children.size());
    LayoutContext ctx{snapshot, shaper, bounds, inner, children, placements};
    behavior.layout_children(ctx, node);
    for (const auto &placement : placements) {
        pending.push_back({placement.id, placement.bounds});
    }
}

Rect ClippedAnchor(const SceneSnapshot &snapshot, contracts::NodeId id)
{
    auto anchor = snapshot.Get(id).bounds;
    auto parent = snapshot.Get(id).parent;
    while (parent) {
        const auto &item = snapshot.Get(parent);
        if (item.style.ClipsContent() || item.kind == Kind::ScrollView) {
            const double right =
                std::min(anchor.x + anchor.width, item.bounds.x + item.bounds.width);
            const double bottom =
                std::min(anchor.y + anchor.height, item.bounds.y + item.bounds.height);
            anchor.x = std::max(anchor.x, item.bounds.x);
            anchor.y = std::max(anchor.y, item.bounds.y);
            anchor.width = std::max(0.0, right - anchor.x);
            anchor.height = std::max(0.0, bottom - anchor.y);
        }
        parent = item.parent;
    }
    return anchor;
}

struct TooltipTransform {
    double scale_x{1}, scale_y{1};
    double translate_x{}, translate_y{};
};

Rect TransformBounds(Rect bounds, const TooltipTransform &transform)
{
    return {bounds.x * transform.scale_x + transform.translate_x,
            bounds.y * transform.scale_y + transform.translate_y, bounds.width * transform.scale_x,
            bounds.height * transform.scale_y};
}

bool TooltipNodeFits(const SceneSnapshot &snapshot, contracts::NodeId id,
                     const SnapshotNode *parent, TooltipTransform &transform)
{
    const auto &node = snapshot.Get(id);
    if (!node.style.visible) {
        return true;
    }
    constexpr double epsilon = 0.001;
    const auto parent_transform = transform;
    if (node.kind == Kind::Visual) {
        const auto &value = node.presentation;
        const auto origin_x = node.bounds.x + node.bounds.width * value.origin_x;
        const auto origin_y = node.bounds.y + node.bounds.height * value.origin_y;
        transform.translate_x +=
            transform.scale_x * (value.translate_x + origin_x * (1 - value.scale_x));
        transform.translate_y +=
            transform.scale_y * (value.translate_y + origin_y * (1 - value.scale_y));
        transform.scale_x *= value.scale_x;
        transform.scale_y *= value.scale_y;
    }
    const auto bounds = TransformBounds(node.bounds, transform);
    if (bounds.width <= 0 || bounds.height <= 0) {
        return false;
    }
    if (parent) {
        const auto parent_bounds = TransformBounds(parent->bounds, parent_transform);
        if (bounds.x + epsilon < parent_bounds.x || bounds.y + epsilon < parent_bounds.y ||
            bounds.x + bounds.width > parent_bounds.x + parent_bounds.width + epsilon ||
            bounds.y + bounds.height > parent_bounds.y + parent_bounds.height + epsilon) {
            return false;
        }
        if (parent->kind == Kind::Tooltip || parent->style.ClipsContent()) {
            const contracts::SurfaceInputRegion clip{parent->bounds, parent->style.radius};
            for (const auto point :
                 {contracts::LogicalPoint{bounds.x, bounds.y},
                  contracts::LogicalPoint{bounds.x + bounds.width, bounds.y},
                  contracts::LogicalPoint{bounds.x, bounds.y + bounds.height},
                  contracts::LogicalPoint{bounds.x + bounds.width, bounds.y + bounds.height}}) {
                const contracts::LogicalPoint local{
                    (point.x - parent_transform.translate_x) / parent_transform.scale_x,
                    (point.y - parent_transform.translate_y) / parent_transform.scale_y};
                if (!contracts::RoundedRegionContains(local, clip, true)) {
                    return false;
                }
            }
        }
    }
    if (node.kind == Kind::Text &&
        (node.shaped.width > node.bounds.width + epsilon ||
         node.shaped.height > node.bounds.height + epsilon ||
         (!node.text.empty() && (node.shaped.width <= 0 || node.shaped.height <= 0)))) {
        return false;
    }
    return true;
}

bool TooltipFitsRootClip(const SnapshotNode &root, Rect bounds)
{
    if (!root.style.ClipsContent()) {
        return true;
    }
    // Noninteractive hints cannot offer scrolling when an arbitrary authored
    // polygon clips their content. Keep them hidden in that unsupported case.
    if (root.contour_source || root.contour_spec) {
        return false;
    }
    const contracts::SurfaceInputRegion clip{root.bounds, root.style.radius};
    for (const auto point :
         {contracts::LogicalPoint{bounds.x, bounds.y},
          contracts::LogicalPoint{bounds.x + bounds.width, bounds.y},
          contracts::LogicalPoint{bounds.x, bounds.y + bounds.height},
          contracts::LogicalPoint{bounds.x + bounds.width, bounds.y + bounds.height}}) {
        if (!contracts::RoundedRegionContains(point, clip, true)) {
            return false;
        }
    }
    return true;
}

} // namespace

struct LayoutWork::Impl {
    enum class Phase { Reset, Measure, Place, Floating, Tooltip, Done };

    struct FitFrame {
        contracts::NodeId id, parent;
        TooltipTransform transform;
        std::size_t cursor{};
        bool entered{};
    };

    SceneSnapshot &snapshot;
    contracts::NodeId root, current;
    Rect bounds;
    bool subtree{}, failed{};
    Phase phase{Phase::Reset};
    std::size_t cursor{}, floating_cursor{}, completed{};
    std::deque<MeasureFrame> measure;
    std::deque<PlaceJob> place;
    std::deque<FitFrame> fit;

    Impl(SceneSnapshot &value, contracts::NodeId identity, Rect rectangle, bool local)
        : snapshot(value), root(identity), current(identity), bounds(rectangle), subtree(local),
          phase(local ? Phase::Measure : Phase::Reset)
    {
        snapshot.Get(root).has_width_dependent_text = false;
        measure.push_back({root});
    }

    void FinishMeasurement(const ShapeText &shaper)
    {
        phase = Phase::Place;
        if (current == root) {
            place.push_back({root, bounds});
            return;
        }
        auto &node = snapshot.Get(current);
        const bool tooltip = node.kind == Kind::Tooltip;
        if (!tooltip && node.has_width_dependent_text && node.style.height <= 0.0 &&
            node.intrinsic_size.width > 0.0) {
            ReflowSubtreeForWidth(snapshot, current, node.intrinsic_size.width, shaper);
        }
        const auto size = node.intrinsic_size;
        const auto anchor_rect =
            (!tooltip && node.popup_anchor_rect)
                ? *node.popup_anchor_rect
                : ClippedAnchor(snapshot, tooltip ? node.tooltip_anchor : node.popup_anchor);
        PopupPlacementRequest request{
            snapshot.Get(root).bounds,
            anchor_rect,
            size,
            tooltip ? size.width : 0.0,
            tooltip ? size.height : 0.0,
            8.0,
            tooltip ? 8.0 : node.style.popup_gap,
            tooltip ? ui::PopupPlacement::Auto : node.style.popup_placement,
            tooltip ? ui::PopupAnchorAlign::Center : node.style.popup_anchor_align};
        if (!tooltip && node.contour_spec) {
            request.gap += contracts::PanelNeckHeight(*node.contour_spec);
        }
        const auto placement = PlacePopup(request);
        if (tooltip && (!placement || placement->side == PopupSide::EdgePanel ||
                        placement->width_constrained || placement->height_constrained ||
                        !TooltipFitsRootClip(snapshot.Get(root), placement->bounds))) {
            node.style.visible = false;
            phase = Phase::Floating;
            return;
        }
        if (placement) {
            if (!tooltip) {
                node.popup_placement = *placement;
            }
            place.push_back({current, placement->bounds});
        }
    }

    void CheckTooltip()
    {
        auto &frame = fit.back();
        const auto &node = snapshot.Get(frame.id);
        if (!node.style.visible) {
            fit.pop_back();
        } else if (!frame.entered) {
            frame.entered = true;
            if (!TooltipNodeFits(snapshot, frame.id,
                                 frame.parent ? &snapshot.Get(frame.parent) : nullptr,
                                 frame.transform)) {
                auto &tooltip = snapshot.Get(current);
                tooltip.bounds = {};
                tooltip.style.visible = false;
                fit.clear();
            }
        } else if (frame.cursor < node.children.size()) {
            const auto child = node.children[frame.cursor++];
            fit.push_back({child, frame.id, frame.transform});
        } else {
            fit.pop_back();
        }
        if (fit.empty()) {
            phase = Phase::Floating;
        }
    }

    void Step(const ShapeText &shaper)
    {
        switch (phase) {
        case Phase::Reset:
            if (cursor < snapshot.nodes.size()) {
                auto &node = snapshot.nodes[cursor++];
                node.bounds = {};
                node.popup_placement.reset();
                node.has_width_dependent_text = false;
            } else {
                phase = Phase::Measure;
            }
            break;
        case Phase::Measure:
            if (MeasureStep(snapshot, measure, shaper)) {
                FinishMeasurement(shaper);
            }
            break;
        case Phase::Place:
            if (!place.empty()) {
                const auto job = place.front();
                place.pop_front();
                PlaceNode(snapshot, job.id, job.bounds, shaper, place);
            } else if (subtree) {
                phase = Phase::Done;
            } else if (snapshot.Get(current).kind == Kind::Tooltip && current != root) {
                fit.push_back({current, {}, {}});
                phase = Phase::Tooltip;
            } else {
                phase = Phase::Floating;
            }
            break;
        case Phase::Floating: {
            const auto &children = snapshot.Get(root).children;
            if (floating_cursor == children.size()) {
                phase = Phase::Done;
                break;
            }
            current = children[floating_cursor++];
            auto &node = snapshot.Get(current);
            if (!IsFloatingKind(node.kind) || !node.style.visible) {
                break;
            }
            if (node.kind == Kind::Tooltip && !node.tooltip_anchor) {
                node.style.visible = false;
                break;
            }
            node.has_width_dependent_text = false;
            measure.push_back({current});
            phase = Phase::Measure;
            break;
        }
        case Phase::Tooltip:
            CheckTooltip();
            break;
        case Phase::Done:
            break;
        }
    }
};

LayoutWork::LayoutWork(SceneSnapshot &snapshot, contracts::LogicalSize viewport)
{
    if (!snapshot.root) {
        throw std::invalid_argument("Layout needs a root");
    }
    const auto inset = snapshot.Get(snapshot.root).style.inset;
    impl_ = std::make_unique<Impl>(snapshot, snapshot.root,
                                   Rect{inset, inset, std::max(0.0, viewport.width - 2 * inset),
                                        std::max(0.0, viewport.height - 2 * inset)},
                                   false);
}

LayoutWork::LayoutWork(SceneSnapshot &snapshot, contracts::NodeId root, Rect bounds)
{
    if (!root || !std::isfinite(bounds.x) || !std::isfinite(bounds.y) ||
        !std::isfinite(bounds.width) || !std::isfinite(bounds.height) || bounds.width <= 0 ||
        bounds.height <= 0) {
        throw std::invalid_argument("Popup local layout requires finite positive bounds");
    }
    impl_ = std::make_unique<Impl>(snapshot, root, bounds, true);
}

LayoutWork::~LayoutWork() = default;

bool LayoutWork::Ready() const noexcept
{
    return impl_->phase == Impl::Phase::Done;
}

std::size_t LayoutWork::CompletedWork() const noexcept
{
    return impl_->completed;
}

bool LayoutWork::Advance(const ShapeText &shaper, std::size_t max_work,
                         std::chrono::steady_clock::time_point deadline)
{
    if (impl_->failed) {
        throw std::logic_error("Failed layout work cannot resume");
    }
    if (!shaper) {
        throw std::invalid_argument("Layout needs a text shaper");
    }
    try {
        const bool unbounded = deadline == std::chrono::steady_clock::time_point::max();
        while (!Ready() && max_work && (unbounded || std::chrono::steady_clock::now() < deadline)) {
            impl_->Step(shaper);
            ++impl_->completed;
            --max_work;
        }
    } catch (...) {
        impl_->failed = true;
        throw;
    }
    return Ready();
}

void LayoutEngine::Compute(SceneSnapshot &snapshot, contracts::LogicalSize viewport,
                           const ShapeText &shaper)
{
    LayoutWork work(snapshot, viewport);
    work.Advance(shaper, std::numeric_limits<std::size_t>::max(),
                 std::chrono::steady_clock::time_point::max());
}

void LayoutEngine::ComputeSubtree(SceneSnapshot &snapshot, contracts::NodeId root,
                                  contracts::LogicalRect bounds, const ShapeText &shaper)
{
    LayoutWork work(snapshot, root, bounds);
    work.Advance(shaper, std::numeric_limits<std::size_t>::max(),
                 std::chrono::steady_clock::time_point::max());
}

contracts::LogicalSize LayoutEngine::MeasureContent(SceneSnapshot &snapshot,
                                                    contracts::LogicalSize min_size,
                                                    contracts::LogicalSize max_size,
                                                    const ShapeText &shaper)
{
    const double min_w = std::max(1.0, min_size.width);
    const double max_w = std::max(min_w, max_size.width);
    const double min_h = std::max(1.0, min_size.height);
    const double max_h = std::max(min_h, max_size.height);
    if (!snapshot.root || !shaper) {
        return {min_w, min_h};
    }

    snapshot.Get(snapshot.root).has_width_dependent_text = false;
    std::deque<MeasureFrame> stack;
    stack.push_back({snapshot.root});
    while (!stack.empty()) {
        MeasureStep(snapshot, stack, shaper);
    }

    const auto &root_initial = snapshot.Get(snapshot.root);
    const double target_w = std::clamp(std::ceil(root_initial.intrinsic_size.width), min_w, max_w);
    if (root_initial.has_width_dependent_text) {
        ReflowSubtreeForWidth(snapshot, snapshot.root, target_w, shaper);
    }

    const double target_h =
        std::clamp(std::ceil(snapshot.Get(snapshot.root).intrinsic_size.height), min_h, max_h);
    return {target_w, target_h};
}
} // namespace prism::runtime
