#include "prism/runtime/layout_engine.hpp"
#include "prism/contracts/rounded_region.hpp"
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

bool Container(Kind kind)
{
    return kind == Kind::Row || kind == Kind::Column || kind == Kind::Box || IsFloatingKind(kind) ||
           IsInteractionOwner(kind) || IsChoiceGroup(kind) || kind == Kind::ScrollView ||
           kind == Kind::Visual;
}

ShapedText ShapeLines(std::string_view text, const Style &style, const ShapeText &shaper)
{
    ShapedText result;
    std::size_t start = 0;
    for (;;) {
        const auto end = text.find_first_of("\r\n", start);
        const auto line = text.substr(start, end == std::string_view::npos ? end : end - start);
        auto shaped = shaper(line, style.font_size);
        if (!std::isfinite(shaped.width) || !std::isfinite(shaped.height) || shaped.width < 0 ||
            shaped.height < 0) {
            throw std::invalid_argument("Invalid line shaping metrics");
        }

        const double height = std::max(style.line_height, shaped.height);
        const double offset = result.height + (height - shaped.height) / 2;
        for (auto glyph : shaped.glyphs) {
            glyph.origin.y += offset;
            result.glyphs.push_back(glyph);
        }
        result.width = std::max(result.width, shaped.width);
        result.height += height;

        if (end == std::string_view::npos) {
            break;
        }
        start = end + 1;
        if (text[end] == '\r' && start < text.size() && text[start] == '\n') {
            ++start;
        }
    }
    return result;
}

Size MeasureNode(SceneSnapshot &snapshot, contracts::NodeId id, const ShapeText &shaper,
                 Size natural, std::size_t visible_count)
{
    auto &node = snapshot.Get(id);
    if (!node.style.visible) {
        return {};
    }
    if (node.kind == Kind::Text) {
        node.shaped = ShapeLines(node.text, node.style, shaper);
        natural = {node.shaped.width, node.shaped.height};
    } else if (node.kind == Kind::Image && node.image_ready) {
        natural = node.intrinsic_size;
    } else if (node.kind == Kind::Icon || node.kind == Kind::IconButton) {
        natural = {24, 24};
    } else if (node.kind == Kind::Toggle) {
        natural = {38, 22};
    } else if (node.kind == Kind::Progress) {
        natural = {80, 5};
    } else if (node.kind == Kind::Separator) {
        natural = {1, 24};
    } else {
        if (visible_count) {
            const auto gaps = node.style.spacing * (visible_count - 1);
            if ((node.kind == Kind::Row || node.kind == Kind::SegmentGroup)) {
                natural.width += gaps;
            }
            if ((node.kind == Kind::Column || node.kind == Kind::RadioGroup)) {
                natural.height += gaps;
            }
        }
    }
    natural.width += 2 * PadX(node.style);
    natural.height += 2 * PadY(node.style);
    if (node.style.width > 0) {
        natural.width = node.style.width;
    }
    if (node.style.height > 0) {
        natural.height = node.style.height;
    }
    node.intrinsic_size = natural;
    return natural;
}

bool MeasureLeaf(const SnapshotNode &node)
{
    return node.kind == Kind::Text || (node.kind == Kind::Image && node.image_ready) ||
           node.kind == Kind::Icon || node.kind == Kind::IconButton || node.kind == Kind::Toggle ||
           node.kind == Kind::Progress || node.kind == Kind::Separator;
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
            stack.push_back({child});
        }
        return false;
    }

    auto size = MeasureNode(snapshot, frame.id, shaper, frame.natural, frame.visible_count);
    const auto inset = node.style.inset * 2;
    stack.pop_back();
    if (stack.empty()) {
        return true;
    }
    size.width += inset;
    size.height += inset;
    auto &parent = stack.back();
    const auto kind = snapshot.Get(parent.id).kind;
    ++parent.visible_count;
    if (kind == Kind::Row || kind == Kind::SegmentGroup) {
        parent.natural.width += size.width;
        parent.natural.height = std::max(parent.natural.height, size.height);
    } else if (kind == Kind::Column || kind == Kind::RadioGroup) {
        parent.natural.height += size.height;
        parent.natural.width = std::max(parent.natural.width, size.width);
    } else {
        parent.natural.width = std::max(parent.natural.width, size.width);
        parent.natural.height = std::max(parent.natural.height, size.height);
    }
    return false;
}

struct PlaceJob {
    contracts::NodeId id;
    Rect bounds;
};

double Offset(std::string_view align, double available, double length)
{
    if (align == "center") {
        return std::max(0.0, (available - length) / 2);
    }
    if (align == "end" || align == "right") {
        return std::max(0.0, available - length);
    }
    return 0;
}

void PlaceNode(SceneSnapshot &snapshot, contracts::NodeId id, Rect bounds,
               std::deque<PlaceJob> &pending)
{
    auto &node = snapshot.Get(id);
    if (!node.style.visible) {
        return;
    }
    node.bounds = bounds;
    if (!Container(node.kind)) {
        return;
    }
    std::vector<contracts::NodeId> children;
    for (auto child : node.children) {
        if (snapshot.Get(child).style.visible && !IsFloatingKind(snapshot.Get(child).kind)) {
            children.push_back(child);
        }
    }
    const double px = PadX(node.style), py = PadY(node.style);
    Rect inner{bounds.x + px, bounds.y + py, std::max(0.0, bounds.width - 2 * px),
               std::max(0.0, bounds.height - 2 * py)};
    if (node.kind == Kind::ScrollView) {
        node.scroll_content_height = 0;
        for (const auto child_id : children) {
            const auto &child = snapshot.Get(child_id);
            if (child.kind != Kind::Visual) {
                node.scroll_content_height = child.intrinsic_size.height + 2 * child.style.inset;
            }
        }
        node.scroll_offset = std::clamp(node.scroll_offset, 0.0,
                                        std::max(0.0, node.scroll_content_height - bounds.height));
        for (const auto child_id : children) {
            const auto &child = snapshot.Get(child_id);
            if (child.kind == Kind::Visual) {
                pending.push_back({child_id, bounds});
                continue;
            }
            const double margin = child.style.inset;
            const double width = std::max(0.0, bounds.width - 2 * margin);
            pending.push_back({child_id,
                               {bounds.x + margin, bounds.y + margin - node.scroll_offset,
                                child.style.width > 0 ? std::min(width, child.style.width) : width,
                                child.intrinsic_size.height}});
        }
        return;
    }
    if (node.kind == Kind::Box || IsFloatingKind(node.kind) || IsInteractionOwner(node.kind) ||
        node.kind == Kind::Visual) {
        double centered_width = 0;
        for (auto child_id : children) {
            const auto &child = snapshot.Get(child_id);
            if (child.style.anchor == "center") {
                centered_width =
                    std::max(centered_width, child.style.width > 0 ? child.style.width
                                                                   : child.intrinsic_size.width);
            }
        }
        for (auto child_id : children) {
            const auto &child = snapshot.Get(child_id);
            const auto &style = child.style;
            const double margin = style.inset;
            const double available_w = std::max(0.0, inner.width - 2 * margin),
                         available_h = std::max(0.0, inner.height - 2 * margin);
            const bool positioned = style.x.has_value() || style.y.has_value();
            const double side_limit =
                !positioned && centered_width > 0 &&
                        (style.anchor == "left" || style.anchor == "right")
                    ? std::max(0.0, (available_w - centered_width) / 2 - node.style.spacing)
                    : available_w;
            const bool anchored = style.anchor != "fill";
            const double w = style.x && style.width > 0
                                 ? style.width
                                 : std::min(side_limit, style.width > 0 ? style.width
                                                        : anchored      ? child.intrinsic_size.width
                                                                        : available_w);
            const double h =
                style.y && style.height > 0
                    ? style.height
                    : std::min(available_h, style.height > 0           ? style.height
                                            : child.kind == Kind::Text ? child.intrinsic_size.height
                                                                       : available_h);
            const auto horizontal = style.anchor == "left"     ? "start"
                                    : style.anchor == "center" ? "center"
                                    : style.anchor == "right"  ? "end"
                                                               : node.style.align.c_str();
            const double place_x = style.x
                                       ? (inner.x + *style.x)
                                       : (inner.x + margin + Offset(horizontal, available_w, w));
            const double place_y =
                style.y ? (inner.y + *style.y)
                        : (inner.y + margin + Offset(node.style.justify, available_h, h));
            pending.push_back({child_id, {place_x, place_y, w, h}});
        }
        return;
    }
    const bool row = (node.kind == Kind::Row || node.kind == Kind::SegmentGroup);
    const double main = row ? inner.width : inner.height, cross = row ? inner.height : inner.width;
    double gap = node.style.spacing;
    double fixed = gap * (children.empty() ? 0 : children.size() - 1), total_weight = 0;
    std::vector<double> lengths, weights;
    for (auto child_id : children) {
        const auto &child = snapshot.Get(child_id);
        const double explicit_size = row ? child.style.width : child.style.height;
        const double weight = child.style.flex > 0 ? child.style.flex
                              : explicit_size == 0 && Container(child.kind) &&
                                      !IsChoiceGroup(child.kind) && child.kind != Kind::Slider
                                  ? 1
                                  : 0;
        const double length = weight > 0 ? 0
                              : row      ? child.intrinsic_size.width
                                         : child.intrinsic_size.height;
        fixed += length + 2 * child.style.inset;
        total_weight += weight;
        lengths.push_back(length);
        weights.push_back(weight);
    }
    const double remaining = std::max(0.0, main - fixed);
    if (total_weight > 0) {
        for (std::size_t i = 0; i < lengths.size(); ++i) {
            lengths[i] += remaining * weights[i] / total_weight;
        }
    }
    double cursor = (row ? inner.x : inner.y) +
                    Offset(node.style.justify, main, fixed + (total_weight > 0 ? remaining : 0));
    if (total_weight == 0 && node.style.justify == "spaceBetween" && lengths.size() > 1) {
        gap += remaining / (lengths.size() - 1);
    }
    for (std::size_t i = 0; i < children.size(); ++i) {
        const auto child_id = children[i];
        const auto &child = snapshot.Get(child_id);
        const double margin = child.style.inset;
        const double explicit_cross = row ? child.style.height : child.style.width;
        const double available_cross = std::max(0.0, cross - 2 * margin);
        const double natural_cross = row ? child.intrinsic_size.height : child.intrinsic_size.width;
        // An automatic image retains its decoded size in flow containers;
        // explicit dimensions (or a Card fill slot) select a scaling target.
        const double other =
            std::min(available_cross, explicit_cross > 0 ? explicit_cross
                                      : node.style.align == "stretch" && child.kind != Kind::Image
                                          ? available_cross
                                          : natural_cross);
        const double start =
            (row ? inner.y : inner.x) + margin + Offset(node.style.align, available_cross, other);
        pending.push_back({child_id, row ? Rect{cursor + margin, start, lengths[i], other}
                                         : Rect{start, cursor + margin, other, lengths[i]}});
        cursor += lengths[i] + 2 * margin + gap;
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
        measure.push_back({root});
    }

    void FinishMeasurement()
    {
        phase = Phase::Place;
        if (current == root) {
            place.push_back({root, bounds});
            return;
        }
        auto &node = snapshot.Get(current);
        const bool tooltip = node.kind == Kind::Tooltip;
        const auto size = node.intrinsic_size;
        PopupPlacementRequest request{
            snapshot.Get(root).bounds,
            ClippedAnchor(snapshot, tooltip ? node.tooltip_anchor : node.popup_anchor), size,
            tooltip ? size.width : std::min(160.0, size.width),
            tooltip ? size.height : std::min(80.0, size.height)};
        if (tooltip) {
            request.horizontal_alignment = PopupHorizontalAlignment::Center;
        } else if (node.contour_spec) {
            request.gap += contracts::PanelNeckHeight(*node.contour_spec);
            request.horizontal_alignment = PopupHorizontalAlignment::Center;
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
            } else {
                phase = Phase::Measure;
            }
            break;
        case Phase::Measure:
            if (MeasureStep(snapshot, measure, shaper)) {
                FinishMeasurement();
            }
            break;
        case Phase::Place:
            if (!place.empty()) {
                const auto job = place.front();
                place.pop_front();
                PlaceNode(snapshot, job.id, job.bounds, place);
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
} // namespace prism::runtime
