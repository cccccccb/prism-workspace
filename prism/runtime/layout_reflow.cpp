#include "layout_reflow_p.hpp"
#include "prism/runtime/control_registry.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace prism::runtime {

namespace {

using Size = contracts::LogicalSize;

double PadX(const Style &style) noexcept
{
    return style.padding_x < 0.0 ? style.padding : style.padding_x;
}

double PadY(const Style &style) noexcept
{
    return style.padding_y < 0.0 ? style.padding : style.padding_y;
}

std::size_t ResolveGridColumns(const Style &style) noexcept
{
    if (style.columns >= 1.0 && std::isfinite(style.columns)) {
        return std::max<std::size_t>(1U, static_cast<std::size_t>(std::lround(style.columns)));
    }
    return 2U;
}

double ReflowColumnForWidth(SceneSnapshot &snapshot, const SnapshotNode &node, double inner_w,
                            const ShapeText &shaper)
{
    double total_h = 0.0;
    std::size_t count = 0;
    for (const auto child_id : node.children) {
        auto &child = snapshot.Get(child_id);
        if (!child.style.visible || IsFloatingKind(child.kind)) {
            continue;
        }
        if (child.has_width_dependent_text) {
            const double child_w = std::max(0.0, inner_w - 2.0 * child.style.inset);
            ReflowSubtreeForWidth(snapshot, child_id, child_w, shaper);
        }
        total_h += child.intrinsic_size.height + 2.0 * child.style.inset;
        ++count;
    }
    if (count > 1U) {
        total_h += node.style.spacing * static_cast<double>(count - 1U);
    }
    return total_h;
}

double ReflowBoxForWidth(SceneSnapshot &snapshot, const SnapshotNode &node, double inner_w,
                         const ShapeText &shaper)
{
    double max_h = 0.0;
    for (const auto child_id : node.children) {
        auto &child = snapshot.Get(child_id);
        if (!child.style.visible || IsFloatingKind(child.kind)) {
            continue;
        }
        if (child.has_width_dependent_text) {
            const double child_w = std::max(0.0, inner_w - 2.0 * child.style.inset);
            ReflowSubtreeForWidth(snapshot, child_id, child_w, shaper);
        }
        max_h = std::max(max_h, child.intrinsic_size.height + 2.0 * child.style.inset);
    }
    return max_h;
}

double ReflowGridForWidth(SceneSnapshot &snapshot, const SnapshotNode &node, double inner_w,
                          const ShapeText &shaper)
{
    std::vector<contracts::NodeId> visible;
    visible.reserve(node.children.size());
    for (const auto child_id : node.children) {
        const auto &child = snapshot.Get(child_id);
        if (child.style.visible && !IsFloatingKind(child.kind)) {
            visible.push_back(child_id);
        }
    }
    if (visible.empty()) {
        return 0.0;
    }

    const std::size_t cols = ResolveGridColumns(node.style);
    const double gap = node.style.spacing;
    const double cell_w =
        std::max(0.0, (inner_w - gap * static_cast<double>(cols - 1U)) / static_cast<double>(cols));
    double total_h = 0.0;
    std::size_t rows = 0;
    for (std::size_t start = 0; start < visible.size(); start += cols) {
        const std::size_t end = std::min(visible.size(), start + cols);
        double row_h = node.style.row_height > 0.0 ? node.style.row_height : 0.0;
        for (std::size_t i = start; i < end; ++i) {
            auto &child = snapshot.Get(visible[i]);
            if (child.has_width_dependent_text) {
                ReflowSubtreeForWidth(snapshot, visible[i],
                                      std::max(0.0, cell_w - 2.0 * child.style.inset), shaper);
            }
            if (node.style.row_height <= 0.0) {
                row_h = std::max(row_h, child.intrinsic_size.height + 2.0 * child.style.inset);
            }
        }
        total_h += row_h;
        ++rows;
    }
    if (rows > 1U) {
        total_h += gap * static_cast<double>(rows - 1U);
    }
    return total_h;
}

double ReflowRowForWidth(SceneSnapshot &snapshot, const SnapshotNode &node, double inner_w,
                         const ShapeText &shaper)
{
    double max_h = 0.0;
    for (const auto child_id : node.children) {
        auto &child = snapshot.Get(child_id);
        if (!child.style.visible || IsFloatingKind(child.kind)) {
            continue;
        }
        if (child.has_width_dependent_text && child.style.width > 0.0) {
            ReflowSubtreeForWidth(snapshot, child_id, std::min(inner_w, child.style.width), shaper);
        }
        max_h = std::max(max_h, child.intrinsic_size.height + 2.0 * child.style.inset);
    }
    return max_h;
}

} // namespace

Size MeasureTextNode(SnapshotNode &node, const ShapeText &shaper)
{
    const double max_w =
        node.style.width > 0.0 ? std::max(0.0, node.style.width - 2.0 * PadX(node.style)) : 0.0;
    auto laid = TextLayoutEngine::Layout(node.text, node.style.BuildFontSpec(),
                                         node.style.BuildParagraphStyle(max_w), shaper);
    node.shaped = std::move(laid.shaped);
    return {node.shaped.width, node.shaped.height};
}

Size MeasureTextForWidth(SnapshotNode &node, double max_width, const ShapeText &shaper)
{
    const double eff_w = node.style.width > 0.0 ? std::min(max_width, node.style.width) : max_width;
    const double inner_w = std::max(0.0, eff_w - 2.0 * PadX(node.style));
    auto laid = TextLayoutEngine::Layout(node.text, node.style.BuildFontSpec(),
                                         node.style.BuildParagraphStyle(inner_w), shaper);
    node.shaped = std::move(laid.shaped);
    return {node.shaped.width, node.shaped.height};
}

void ReflowSubtreeForWidth(SceneSnapshot &snapshot, contracts::NodeId id, double avail_width,
                           const ShapeText &shaper)
{
    auto &node = snapshot.Get(id);
    if (!node.style.visible || !node.has_width_dependent_text || avail_width <= 0.0) {
        return;
    }

    const double outer_w =
        node.style.width > 0.0 ? std::min(avail_width, node.style.width) : avail_width;
    const auto &behavior = ControlRegistry::Global().BehaviorFor(node.kind);
    if (behavior.measure_for_width) {
        MeasureContext mctx{snapshot, shaper, {}, 0};
        const Size measured = behavior.measure_for_width(mctx, node, outer_w);
        node.intrinsic_size.width =
            node.style.width > 0.0 ? node.style.width : measured.width + 2.0 * PadX(node.style);
        node.intrinsic_size.height =
            node.style.height > 0.0 ? node.style.height : measured.height + 2.0 * PadY(node.style);
        return;
    }

    const double inner_w = std::max(0.0, outer_w - 2.0 * PadX(node.style));
    double content_h = 0.0;
    switch (ui::MetaOf(node.kind).layout_role) {
    case ui::LayoutRole::Column:
        content_h = ReflowColumnForWidth(snapshot, node, inner_w, shaper);
        break;
    case ui::LayoutRole::Grid:
        content_h = ReflowGridForWidth(snapshot, node, inner_w, shaper);
        break;
    case ui::LayoutRole::Row:
        content_h = ReflowRowForWidth(snapshot, node, inner_w, shaper);
        break;
    case ui::LayoutRole::Box:
    case ui::LayoutRole::Scroll:
        content_h = ReflowBoxForWidth(snapshot, node, inner_w, shaper);
        break;
    case ui::LayoutRole::Leaf:
        return;
    }

    if (node.style.height <= 0.0) {
        node.intrinsic_size.height = content_h + 2.0 * PadY(node.style);
    }
}

} // namespace prism::runtime
