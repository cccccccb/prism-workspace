#include "prism/contracts/layout_template.hpp"

#include <algorithm>
#include <cmath>
#include <set>

namespace prism::contracts {
namespace {

bool ValidateNodeSubtree(const std::vector<LayoutTemplateNode> &nodes, std::uint32_t index,
                         std::vector<bool> &visited, std::set<std::uint32_t> &slot_indices,
                         std::uint32_t depth) noexcept
{
    if (index >= nodes.size() || depth > 16U || visited[index]) {
        return false;
    }
    visited[index] = true;

    const auto &node = nodes[index];
    if (!node.is_split) {
        return slot_indices.insert(node.slot_index).second;
    }

    if (node.axis != LayoutArrangement::Horizontal && node.axis != LayoutArrangement::Vertical) {
        return false;
    }
    if (!std::isfinite(node.ratio) || node.ratio < 0.15 || node.ratio > 0.85) {
        return false;
    }
    return ValidateNodeSubtree(nodes, node.first_child, visited, slot_indices, depth + 1U) &&
           ValidateNodeSubtree(nodes, node.second_child, visited, slot_indices, depth + 1U);
}

void CollectSlots(const std::vector<LayoutTemplateNode> &nodes, std::uint32_t index,
                  LogicalRect area, double gap, std::vector<LayoutTemplateSlotRect> &out)
{
    if (index >= nodes.size()) {
        return;
    }

    const auto &node = nodes[index];
    if (!node.is_split) {
        out.push_back({node.slot_index, area});
        return;
    }

    const double ratio = std::clamp(node.ratio, 0.15, 0.85);
    const double eff_gap = std::max(0.0, gap);
    if (node.axis == LayoutArrangement::Horizontal) {
        const double avail_w = std::max(0.0, area.width - eff_gap);
        const double first_w = avail_w * ratio;
        const double second_w = std::max(0.0, avail_w - first_w);
        CollectSlots(nodes, node.first_child, {area.x, area.y, first_w, area.height}, eff_gap, out);
        CollectSlots(nodes, node.second_child,
                     {area.x + first_w + eff_gap, area.y, second_w, area.height}, eff_gap, out);
        return;
    }

    const double avail_h = std::max(0.0, area.height - eff_gap);
    const double first_h = avail_h * ratio;
    const double second_h = std::max(0.0, avail_h - first_h);
    CollectSlots(nodes, node.first_child, {area.x, area.y, area.width, first_h}, eff_gap, out);
    CollectSlots(nodes, node.second_child,
                 {area.x, area.y + first_h + eff_gap, area.width, second_h}, eff_gap, out);
}

} // namespace

const LayoutTemplate *LayoutTemplateCatalog::FindById(std::string_view id) const noexcept
{
    for (const auto &entry : templates) {
        if (entry.id == id) {
            return &entry;
        }
    }
    return nullptr;
}

bool ValidateLayoutTemplate(const LayoutTemplate &tmpl) noexcept
{
    if (tmpl.id.empty() || tmpl.id.size() > 64U || tmpl.name.empty() || tmpl.name.size() > 64U ||
        tmpl.nodes.empty() || tmpl.nodes.size() > kMaxLayoutTemplateNodes) {
        return false;
    }

    std::vector<bool> visited(tmpl.nodes.size(), false);
    std::set<std::uint32_t> slot_indices;
    if (!ValidateNodeSubtree(tmpl.nodes, 0U, visited, slot_indices, 0U)) {
        return false;
    }

    for (const bool seen : visited) {
        if (!seen) {
            return false;
        }
    }

    if (slot_indices.empty() || slot_indices.size() != tmpl.slot_count) {
        return false;
    }
    for (std::uint32_t expected = 0U; expected < tmpl.slot_count; ++expected) {
        if (!slot_indices.contains(expected)) {
            return false;
        }
    }
    return true;
}

std::vector<LayoutTemplateSlotRect> ComputeLayoutTemplateSlots(const LayoutTemplate &tmpl,
                                                               LogicalRect area, double gap)
{
    std::vector<LayoutTemplateSlotRect> out;
    if (!ValidateLayoutTemplate(tmpl) || area.width <= 0.0 || area.height <= 0.0) {
        return out;
    }

    out.reserve(tmpl.slot_count);
    CollectSlots(tmpl.nodes, 0U, area, gap, out);
    std::sort(out.begin(), out.end(),
              [](const LayoutTemplateSlotRect &a, const LayoutTemplateSlotRect &b) {
                  return a.slot_index < b.slot_index;
              });
    return out;
}

} // namespace prism::contracts
