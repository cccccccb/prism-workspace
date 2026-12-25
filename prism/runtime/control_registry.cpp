#include "prism/runtime/control_registry.hpp"
#include "layout_reflow_p.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace prism::runtime {

namespace {

using Rect = contracts::LogicalRect;
using Size = contracts::LogicalSize;

bool IsContainerKind(Kind kind) noexcept
{
    return ui::MetaOf(kind).layout_role != ui::LayoutRole::Leaf;
}

double AlignOffset(ui::Align align, double available, double length) noexcept
{
    switch (align) {
    case ui::Align::Center:
        return std::max(0.0, (available - length) / 2.0);
    case ui::Align::End:
        return std::max(0.0, available - length);
    case ui::Align::Start:
    case ui::Align::Stretch:
        return 0.0;
    }
    return 0.0;
}

double JustifyOffset(ui::Justify justify, double available, double length) noexcept
{
    switch (justify) {
    case ui::Justify::Center:
        return std::max(0.0, (available - length) / 2.0);
    case ui::Justify::End:
        return std::max(0.0, available - length);
    case ui::Justify::Start:
    case ui::Justify::SpaceBetween:
        return 0.0;
    }
    return 0.0;
}

constexpr bool IsSideAnchor(ui::Anchor anchor) noexcept
{
    return anchor == ui::Anchor::Left || anchor == ui::Anchor::Right;
}

constexpr bool IsHorizontalAnchor(ui::Anchor anchor) noexcept
{
    return anchor == ui::Anchor::Left || anchor == ui::Anchor::Right ||
           anchor == ui::Anchor::Center;
}

constexpr bool IsVerticalAnchor(ui::Anchor anchor) noexcept
{
    return anchor == ui::Anchor::Top || anchor == ui::Anchor::Bottom;
}

constexpr ui::Align ResolveBoxHorizontalAlign(ui::Anchor anchor, ui::Align fallback) noexcept
{
    switch (anchor) {
    case ui::Anchor::Left:
        return ui::Align::Start;
    case ui::Anchor::Center:
        return ui::Align::Center;
    case ui::Anchor::Right:
        return ui::Align::End;
    case ui::Anchor::Fill:
    case ui::Anchor::Top:
    case ui::Anchor::Bottom:
        return fallback;
    }
    return fallback;
}

constexpr ui::Justify ResolveBoxVerticalAlign(ui::Anchor anchor, ui::Justify fallback) noexcept
{
    switch (anchor) {
    case ui::Anchor::Top:
        return ui::Justify::Start;
    case ui::Anchor::Bottom:
        return ui::Justify::End;
    case ui::Anchor::Fill:
    case ui::Anchor::Center:
    case ui::Anchor::Left:
    case ui::Anchor::Right:
        return fallback;
    }
    return fallback;
}

std::size_t ResolveGridColumns(const Style &style) noexcept
{
    if (style.columns >= 1.0 && std::isfinite(style.columns)) {
        return std::max<std::size_t>(1U, static_cast<std::size_t>(std::lround(style.columns)));
    }
    return 2U;
}

Size MeasureTextNodeCallback(MeasureContext &ctx, SnapshotNode &node)
{
    return MeasureTextNode(node, ctx.shaper);
}

Size MeasureTextForWidthCallback(MeasureContext &ctx, SnapshotNode &node, double max_width)
{
    return MeasureTextForWidth(node, max_width, ctx.shaper);
}

Size MeasureImageNode(MeasureContext &, SnapshotNode &node)
{
    return node.image_ready ? node.intrinsic_size : Size{};
}

Size MeasureIconNode(MeasureContext &, SnapshotNode &)
{
    return {24.0, 24.0};
}

Size MeasureToggleNode(MeasureContext &, SnapshotNode &)
{
    return {38.0, 22.0};
}

Size MeasureProgressNode(MeasureContext &, SnapshotNode &)
{
    return {80.0, 5.0};
}

Size MeasureSeparatorNode(MeasureContext &, SnapshotNode &)
{
    return {1.0, 24.0};
}

Size MeasureRowContainer(MeasureContext &ctx, SnapshotNode &node)
{
    Size natural = ctx.children_natural;
    if (ctx.visible_children > 0U) {
        natural.width += node.style.spacing * static_cast<double>(ctx.visible_children - 1U);
    }
    return natural;
}

Size MeasureColumnContainer(MeasureContext &ctx, SnapshotNode &node)
{
    Size natural = ctx.children_natural;
    if (ctx.visible_children > 0U) {
        natural.height += node.style.spacing * static_cast<double>(ctx.visible_children - 1U);
    }
    return natural;
}

Size MeasureGridContainer(MeasureContext &ctx, SnapshotNode &node)
{
    std::vector<contracts::NodeId> visible;
    visible.reserve(node.children.size());
    for (const auto child_id : node.children) {
        const auto &child = ctx.snapshot.Get(child_id);
        if (child.style.visible && !IsFloatingKind(child.kind)) {
            visible.push_back(child_id);
        }
    }
    if (visible.empty()) {
        return {};
    }

    const std::size_t cols = ResolveGridColumns(node.style);
    const double gap = node.style.spacing;
    double max_cell_w = 0.0;
    double total_h = 0.0;
    std::size_t row_count = 0;

    for (std::size_t row_start = 0; row_start < visible.size(); row_start += cols) {
        const std::size_t row_end = std::min(visible.size(), row_start + cols);
        double row_h = node.style.row_height > 0.0 ? node.style.row_height : 0.0;
        for (std::size_t i = row_start; i < row_end; ++i) {
            const auto &child = ctx.snapshot.Get(visible[i]);
            const double inset = child.style.inset * 2.0;
            max_cell_w = std::max(max_cell_w, child.intrinsic_size.width + inset);
            if (node.style.row_height <= 0.0) {
                row_h = std::max(row_h, child.intrinsic_size.height + inset);
            }
        }
        total_h += row_h;
        ++row_count;
    }

    const std::size_t used_cols = std::min(cols, visible.size());
    const double total_w =
        max_cell_w * static_cast<double>(used_cols) + gap * static_cast<double>(used_cols - 1U);
    if (row_count > 1U) {
        total_h += gap * static_cast<double>(row_count - 1U);
    }
    return {total_w, total_h};
}

Size MeasureDefaultContainer(MeasureContext &ctx, SnapshotNode &)
{
    return ctx.children_natural;
}

void LayoutScrollViewChildren(LayoutContext &ctx, SnapshotNode &node)
{
    const Rect &bounds = ctx.outer_bounds;
    node.scroll_content_height = 0.0;
    for (const auto child_id : ctx.children) {
        const auto &child = ctx.snapshot.Get(child_id);
        if (child.kind != Kind::Visual) {
            const double margin = child.style.inset;
            const double avail_w = std::max(0.0, bounds.width - 2.0 * margin);
            const double width =
                child.style.width > 0.0 ? std::min(avail_w, child.style.width) : avail_w;
            if (child.has_width_dependent_text) {
                ReflowSubtreeForWidth(ctx.snapshot, child_id, width, ctx.shaper);
            }
            node.scroll_content_height =
                ctx.snapshot.Get(child_id).intrinsic_size.height + 2.0 * margin;
        }
    }
    node.scroll_offset = std::clamp(node.scroll_offset, 0.0,
                                    std::max(0.0, node.scroll_content_height - bounds.height));

    for (const auto child_id : ctx.children) {
        const auto &child = ctx.snapshot.Get(child_id);
        if (child.kind == Kind::Visual) {
            ctx.out.push_back({child_id, bounds});
            continue;
        }
        const double margin = child.style.inset;
        const double width = std::max(0.0, bounds.width - 2.0 * margin);
        ctx.out.push_back({child_id,
                           {bounds.x + margin, bounds.y + margin - node.scroll_offset,
                            child.style.width > 0.0 ? std::min(width, child.style.width) : width,
                            child.intrinsic_size.height}});
    }
}

void LayoutBoxChildren(LayoutContext &ctx, SnapshotNode &node)
{
    const Rect &inner = ctx.inner_bounds;
    double centered_width = 0.0;
    for (const auto child_id : ctx.children) {
        const auto &child = ctx.snapshot.Get(child_id);
        if (child.style.anchor == ui::Anchor::Center) {
            centered_width =
                std::max(centered_width,
                         child.style.width > 0.0 ? child.style.width : child.intrinsic_size.width);
        }
    }

    for (const auto child_id : ctx.children) {
        const auto &child_ref = ctx.snapshot.Get(child_id);
        const auto &style = child_ref.style;
        const double margin = style.inset;
        const double available_w = std::max(0.0, inner.width - 2.0 * margin);
        const double available_h = std::max(0.0, inner.height - 2.0 * margin);
        const bool positioned = style.x.has_value() || style.y.has_value();
        const double side_limit =
            !positioned && centered_width > 0.0 && IsSideAnchor(style.anchor)
                ? std::max(0.0, (available_w - centered_width) / 2.0 - node.style.spacing)
                : available_w;
        const double reflow_limit =
            style.x && style.width > 0.0
                ? style.width
                : std::min(side_limit, style.width > 0.0 ? style.width : available_w);
        if (child_ref.has_width_dependent_text) {
            ReflowSubtreeForWidth(ctx.snapshot, child_id, reflow_limit, ctx.shaper);
        }
        const auto &child = ctx.snapshot.Get(child_id);
        const bool shrink_text_width = child.kind == Kind::Text &&
                                       style.text_align == contracts::TextAlign::Start &&
                                       style.text_wrap == contracts::TextWrap::None;
        const double w = style.x && style.width > 0.0
                             ? style.width
                             : std::min(side_limit, style.width > 0.0 ? style.width
                                                    : (style.fit_width || shrink_text_width ||
                                                       IsHorizontalAnchor(style.anchor))
                                                        ? child.intrinsic_size.width
                                                        : style.ClampWidth(available_w));
        const double h =
            style.y && style.height > 0.0
                ? style.height
                : std::min(available_h, style.height > 0.0 ? style.height
                                        : (style.fit_height || child.kind == Kind::Text ||
                                           IsVerticalAnchor(style.anchor))
                                            ? child.intrinsic_size.height
                                            : style.ClampHeight(available_h));
        const ui::Align horizontal = ResolveBoxHorizontalAlign(style.anchor, node.style.align);
        const ui::Justify vertical = ResolveBoxVerticalAlign(style.anchor, node.style.justify);
        const double place_x = style.x
                                   ? (inner.x + *style.x)
                                   : (inner.x + margin + AlignOffset(horizontal, available_w, w));
        const double place_y = style.y
                                   ? (inner.y + *style.y)
                                   : (inner.y + margin + JustifyOffset(vertical, available_h, h));
        ctx.out.push_back({child_id, {place_x, place_y, w, h}});
    }
}

double ResolveFlowWeight(const SnapshotNode &child, bool row) noexcept
{
    if (child.style.flex > 0.0) {
        return child.style.flex;
    }
    const bool fit_main = row ? child.style.fit_width : child.style.fit_height;
    if (fit_main) {
        return 0.0;
    }
    const double explicit_size = row ? child.style.width : child.style.height;
    if (explicit_size == 0.0 && IsContainerKind(child.kind) && !IsChoiceGroup(child.kind) &&
        child.kind != Kind::Slider) {
        return 1.0;
    }
    return 0.0;
}

void LayoutFlowChildren(LayoutContext &ctx, SnapshotNode &node)
{
    if (ctx.children.empty()) {
        return;
    }

    const Rect &inner = ctx.inner_bounds;
    const bool row = ui::MetaOf(node.kind).layout_role == ui::LayoutRole::Row;
    const double main = row ? inner.width : inner.height;
    const double cross = row ? inner.height : inner.width;
    double gap = node.style.spacing;
    double fixed = gap * static_cast<double>(ctx.children.size() - 1U);
    double total_weight = 0.0;

    struct FlowSlot {
        double base_length{0.0};
        double weight{0.0};
    };

    std::vector<FlowSlot> slots;
    slots.reserve(ctx.children.size());

    // Pass 1: reflow width-dependent column children and accumulate fixed lengths & flex weights.
    for (const auto child_id : ctx.children) {
        if (!row) {
            const auto &probe = ctx.snapshot.Get(child_id);
            if (probe.has_width_dependent_text) {
                const double avail_w = std::max(0.0, cross - 2.0 * probe.style.inset);
                const double target_w =
                    probe.style.width > 0.0 ? std::min(avail_w, probe.style.width) : avail_w;
                ReflowSubtreeForWidth(ctx.snapshot, child_id, target_w, ctx.shaper);
            }
        }
        const auto &child = ctx.snapshot.Get(child_id);
        const double weight = ResolveFlowWeight(child, row);
        const double base_length = weight > 0.0 ? 0.0
                                   : row ? child.intrinsic_size.width * child.axis_magnify_scale
                                         : child.intrinsic_size.height * child.axis_magnify_scale;
        fixed += base_length + 2.0 * child.style.inset;
        total_weight += weight;
        slots.push_back({base_length, weight});
    }

    const double remaining = std::max(0.0, main - fixed);
    const double flex_unit = total_weight > 0.0 ? remaining / total_weight : 0.0;
    double cursor =
        (row ? inner.x : inner.y) +
        JustifyOffset(node.style.justify, main, fixed + (total_weight > 0.0 ? remaining : 0.0));
    if (total_weight == 0.0 && node.style.justify == ui::Justify::SpaceBetween &&
        slots.size() > 1U) {
        gap += remaining / static_cast<double>(slots.size() - 1U);
    }

    // Pass 2: resolve final main-axis length (plus row width-reflow) and emit placements.
    for (std::size_t i = 0; i < ctx.children.size(); ++i) {
        const auto child_id = ctx.children[i];
        const double length = slots[i].base_length + flex_unit * slots[i].weight;
        if (row && ctx.snapshot.Get(child_id).has_width_dependent_text) {
            ReflowSubtreeForWidth(ctx.snapshot, child_id, length, ctx.shaper);
        }
        const auto &child = ctx.snapshot.Get(child_id);
        const double margin = child.style.inset;
        const double explicit_cross = row ? child.style.height : child.style.width;
        const double available_cross = std::max(0.0, cross - 2.0 * margin);
        const bool fit_cross = row ? child.style.fit_height : child.style.fit_width;
        const double natural_cross = row ? child.intrinsic_size.height : child.intrinsic_size.width;
        double raw_other =
            explicit_cross > 0.0 ? explicit_cross
            : (!fit_cross && node.style.align == ui::Align::Stretch && child.kind != Kind::Image)
                ? available_cross
                : natural_cross;
        raw_other = row ? child.style.ClampHeight(raw_other) : child.style.ClampWidth(raw_other);
        const double other = std::min(available_cross, raw_other);
        const double start = (row ? inner.y : inner.x) + margin +
                             AlignOffset(node.style.align, available_cross, other);
        ctx.out.push_back({child_id, row ? Rect{cursor + margin, start, length, other}
                                         : Rect{start, cursor + margin, other, length}});
        cursor += length + 2.0 * margin + gap;
    }
}

void LayoutGridChildren(LayoutContext &ctx, SnapshotNode &node)
{
    if (ctx.children.empty()) {
        return;
    }

    const Rect &inner = ctx.inner_bounds;
    const std::size_t cols = ResolveGridColumns(node.style);
    const std::size_t row_count = (ctx.children.size() + cols - 1U) / cols;
    const double gap = node.style.spacing;
    const double cell_w = std::max(0.0, (inner.width - gap * static_cast<double>(cols - 1U)) /
                                            static_cast<double>(cols));

    std::vector<double> row_heights(row_count, 0.0);
    std::size_t auto_rows = 0;
    double fixed_h = gap * static_cast<double>(row_count > 0U ? row_count - 1U : 0U);

    for (std::size_t r = 0; r < row_count; ++r) {
        const std::size_t begin = r * cols;
        const std::size_t end = std::min(ctx.children.size(), begin + cols);
        if (node.style.row_height > 0.0) {
            row_heights[r] = node.style.row_height;
            fixed_h += row_heights[r];
            continue;
        }
        double h = 0.0;
        for (std::size_t i = begin; i < end; ++i) {
            const auto child_id = ctx.children[i];
            if (ctx.snapshot.Get(child_id).has_width_dependent_text) {
                const double margin = ctx.snapshot.Get(child_id).style.inset;
                ReflowSubtreeForWidth(ctx.snapshot, child_id, std::max(0.0, cell_w - 2.0 * margin),
                                      ctx.shaper);
            }
            const auto &child = ctx.snapshot.Get(child_id);
            h = std::max(h, child.intrinsic_size.height + 2.0 * child.style.inset);
        }
        row_heights[r] = h;
        if (h > 0.0) {
            fixed_h += h;
        } else {
            ++auto_rows;
        }
    }

    const double extra_row_h =
        auto_rows > 0U ? std::max(0.0, inner.height - fixed_h) / static_cast<double>(auto_rows)
                       : 0.0;

    double cursor_y = inner.y;
    for (std::size_t r = 0; r < row_count; ++r) {
        const double row_h = row_heights[r] > 0.0 ? row_heights[r] : extra_row_h;
        const std::size_t begin = r * cols;
        const std::size_t end = std::min(ctx.children.size(), begin + cols);
        for (std::size_t i = begin; i < end; ++i) {
            const std::size_t col = i - begin;
            const auto child_id = ctx.children[i];
            const auto &child = ctx.snapshot.Get(child_id);
            const double margin = child.style.inset;
            const double w = std::max(0.0, cell_w - 2.0 * margin);
            const double h = std::max(0.0, row_h - 2.0 * margin);
            const double x = inner.x + static_cast<double>(col) * (cell_w + gap) + margin;
            ctx.out.push_back({child_id, {x, cursor_y + margin, w, h}});
        }
        cursor_y += row_h + gap;
    }
}

void EmitTextVisual(VisualEmitContext &ctx)
{
    if (!ctx.node.shaped.Empty()) {
        ctx.out.emplace_back(TextVisual{ctx.node.shaped, ctx.node.style.font_size,
                                        ctx.node.style.foreground, ctx.node.text_transition});
    }
}

void EmitEditorVisuals(VisualEmitContext &ctx)
{
    const auto &source = ctx.node;
    for (const auto &[rect, color] : source.text_decorations) {
        ctx.out.emplace_back(TextSelectionVisual{{rect}, color});
    }
    if (!source.text_selection.empty()) {
        auto selection = source.style.foreground;
        selection.a = 55;
        ctx.out.emplace_back(TextSelectionVisual{source.text_selection, selection});
    }
    if (source.interaction.focused) {
        ctx.out.emplace_back(TextSelectionVisual{{source.text_caret}, source.style.foreground});
    }
    if (!source.shaped.Empty()) {
        ctx.out.emplace_back(
            TextVisual{source.shaped, source.style.font_size, source.style.foreground});
    } else if (source.text.empty() && !source.placeholder_shaped.Empty()) {
        const contracts::Color fallback_color{
            source.style.foreground.r, source.style.foreground.g, source.style.foreground.b,
            static_cast<std::uint8_t>(source.style.foreground.a / 2)};
        const contracts::Color color = source.style.placeholder_color.value_or(fallback_color);
        ctx.out.emplace_back(TextVisual{source.placeholder_shaped, source.style.font_size, color});
    }
}

void EmitImageVisual(VisualEmitContext &ctx)
{
    if (ctx.node.image_ready) {
        ctx.out.emplace_back(ImageVisual{ctx.node.image, ctx.node.style.image_fit});
    }
}

void EmitIconVisual(VisualEmitContext &ctx)
{
    if (ctx.node.icon.empty()) {
        return;
    }
    contracts::IconPalette palette = ctx.snapshot.icon_palette;
    palette.foreground = ctx.node.style.foreground;
    ctx.out.emplace_back(
        IconVisual{ctx.node.icon, ctx.snapshot.icon_theme, palette, ctx.node.style.padding});
}

void EmitProgressVisuals(VisualEmitContext &ctx)
{
    const double fill_w = std::max(0.0, ctx.node.bounds.width * ctx.node.value);
    ctx.out.emplace_back(RoundedRectVisual{ctx.corner_radius, ctx.node.style.foreground,
                                           std::nullopt,
                                           Rect{0.0, 0.0, fill_w, ctx.node.bounds.height}});
}

void EmitToggleVisuals(VisualEmitContext &ctx)
{
    const auto &controls = ctx.snapshot.controls;
    const Rect &bounds = ctx.node.bounds;
    const double track_radius = std::min(controls.toggle_track_radius, bounds.height / 2.0);
    if (ctx.node.checked) {
        ctx.out.emplace_back(RoundedRectVisual{track_radius, ctx.node.style.foreground,
                                               std::nullopt,
                                               Rect{0.0, 0.0, bounds.width, bounds.height}});
    }

    const double inset =
        std::min(controls.toggle_inset, std::min(bounds.width, bounds.height) / 2.0);
    const double diameter = std::max(0.0, std::min(bounds.width, bounds.height) - 2.0 * inset);
    const double knob_x = ctx.node.checked ? (bounds.width - diameter - inset) : inset;
    const double knob_radius = std::min(controls.toggle_knob_radius, diameter / 2.0);
    ctx.out.emplace_back(RoundedRectVisual{knob_radius, controls.toggle_knob, std::nullopt,
                                           Rect{knob_x, inset, diameter, diameter}});
}

void EmitVideoSurfaceVisual(VisualEmitContext &ctx)
{
    ctx.out.emplace_back(
        ExternalSurfaceVisual{ctx.node.stream_id, ctx.node.style.image_fit, ctx.corner_radius});
}

} // namespace

ControlRegistry::ControlRegistry()
{
    for (std::size_t i = 0; i < ui::kControlCount; ++i) {
        const auto &meta = ui::kControlMetas[i];
        auto &behavior = builtins_[i];
        switch (meta.layout_role) {
        case ui::LayoutRole::Row:
            behavior.measure = &MeasureRowContainer;
            behavior.layout_children = &LayoutFlowChildren;
            break;
        case ui::LayoutRole::Column:
            behavior.measure = &MeasureColumnContainer;
            behavior.layout_children = &LayoutFlowChildren;
            break;
        case ui::LayoutRole::Grid:
            behavior.measure = &MeasureGridContainer;
            behavior.layout_children = &LayoutGridChildren;
            break;
        case ui::LayoutRole::Scroll:
            behavior.measure = &MeasureDefaultContainer;
            behavior.layout_children = &LayoutScrollViewChildren;
            break;
        case ui::LayoutRole::Box:
            behavior.measure = &MeasureDefaultContainer;
            behavior.layout_children = &LayoutBoxChildren;
            break;
        case ui::LayoutRole::Leaf:
            behavior.measure = &MeasureDefaultContainer;
            break;
        }
    }

    auto &text = builtins_[static_cast<std::size_t>(Kind::Text)];
    text.measure = &MeasureTextNodeCallback;
    text.measure_for_width = &MeasureTextForWidthCallback;
    text.emit_visuals = &EmitTextVisual;
    text.is_leaf_measure = true;

    auto &image = builtins_[static_cast<std::size_t>(Kind::Image)];
    image.measure = &MeasureImageNode;
    image.emit_visuals = &EmitImageVisual;
    image.is_leaf_measure = true;

    auto &icon = builtins_[static_cast<std::size_t>(Kind::Icon)];
    icon.measure = &MeasureIconNode;
    icon.emit_visuals = &EmitIconVisual;
    icon.is_leaf_measure = true;

    auto &icon_btn = builtins_[static_cast<std::size_t>(Kind::IconButton)];
    icon_btn.measure = &MeasureIconNode;
    icon_btn.emit_visuals = &EmitIconVisual;
    icon_btn.is_leaf_measure = true;

    auto &progress = builtins_[static_cast<std::size_t>(Kind::Progress)];
    progress.measure = &MeasureProgressNode;
    progress.emit_visuals = &EmitProgressVisuals;
    progress.is_leaf_measure = true;

    auto &toggle = builtins_[static_cast<std::size_t>(Kind::Toggle)];
    toggle.measure = &MeasureToggleNode;
    toggle.emit_visuals = &EmitToggleVisuals;
    toggle.is_leaf_measure = true;

    auto &separator = builtins_[static_cast<std::size_t>(Kind::Separator)];
    separator.measure = &MeasureSeparatorNode;
    separator.is_leaf_measure = true;

    builtins_[static_cast<std::size_t>(Kind::TextField)].emit_visuals = &EmitEditorVisuals;
    builtins_[static_cast<std::size_t>(Kind::TextArea)].emit_visuals = &EmitEditorVisuals;
    builtins_[static_cast<std::size_t>(Kind::VideoSurface)].emit_visuals = &EmitVideoSurfaceVisual;
}

ControlRegistry &ControlRegistry::Global() noexcept
{
    static ControlRegistry instance;
    return instance;
}

const ControlBehavior &ControlRegistry::BehaviorFor(Kind kind) const noexcept
{
    const auto idx = static_cast<std::size_t>(kind);
    return idx < builtins_.size() ? builtins_[idx] : builtins_[0];
}

bool ControlRegistry::RegisterCustomControl(std::string name, ControlBehavior behavior)
{
    if (name.empty()) {
        return false;
    }
    return custom_.emplace(std::move(name), behavior).second;
}

const ControlBehavior *ControlRegistry::FindCustomControl(std::string_view name) const noexcept
{
    const auto it = custom_.find(name);
    return it != custom_.end() ? &it->second : nullptr;
}

} // namespace prism::runtime
