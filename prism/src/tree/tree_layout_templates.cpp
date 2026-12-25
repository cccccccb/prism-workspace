#include "prism/tree/tree_engine.hpp"

#include "prism/wm/window.hpp"

#include <algorithm>
#include <vector>

namespace prism::tree {
namespace {

LayoutMode TemplateAxisToLayoutMode(contracts::LayoutArrangement axis) noexcept
{
    return axis == contracts::LayoutArrangement::Vertical ? LayoutMode::SplitVertical
                                                          : LayoutMode::SplitHorizontal;
}

void ClearContainerChildren(const std::shared_ptr<ContainerNode> &container)
{
    while (!container->GetChildren().empty()) {
        auto child = container->GetChildren().back();
        if (auto sub = std::dynamic_pointer_cast<ContainerNode>(child)) {
            ClearContainerChildren(sub);
        }
        container->RemoveChild(child);
    }
}

void AssignPairFractions(LayoutMode mode, double ratio, const std::shared_ptr<TreeNode> &first,
                         const std::shared_ptr<TreeNode> &second)
{
    const double first_ratio = std::clamp(ratio, 0.15, 0.85);
    const double second_ratio = 1.0 - first_ratio;
    if (mode == LayoutMode::SplitHorizontal) {
        first->SetFractions(first_ratio, 1.0);
        second->SetFractions(second_ratio, 1.0);
    } else {
        first->SetFractions(1.0, first_ratio);
        second->SetFractions(1.0, second_ratio);
    }
}

std::shared_ptr<TreeNode> BuildOverflowSubtree(std::vector<std::shared_ptr<ViewNode>> &views,
                                               std::size_t begin, std::size_t end,
                                               LayoutMode split_mode)
{
    const std::size_t count = end - begin;
    if (count == 1U) {
        return views[begin];
    }

    auto container = std::make_shared<ContainerNode>(split_mode);
    const std::size_t mid = begin + count / 2U;
    const LayoutMode next_mode = split_mode == LayoutMode::SplitHorizontal
                                     ? LayoutMode::SplitVertical
                                     : LayoutMode::SplitHorizontal;
    auto first = BuildOverflowSubtree(views, begin, mid, next_mode);
    auto second = BuildOverflowSubtree(views, mid, end, next_mode);
    const double ratio = static_cast<double>(mid - begin) / static_cast<double>(count);
    AssignPairFractions(split_mode, ratio, first, second);
    container->AddChild(std::move(first));
    container->AddChild(std::move(second));
    return container;
}

std::shared_ptr<TreeNode>
BuildTemplateSubtree(const std::vector<contracts::LayoutTemplateNode> &nodes, std::uint32_t index,
                     std::vector<std::vector<std::shared_ptr<ViewNode>>> &slot_views,
                     std::uint32_t &next_interactive_slot_id, LayoutMode inherited_axis)
{
    const auto &desc = nodes[index];
    if (!desc.is_split) {
        auto &assigned = slot_views[desc.slot_index];
        if (assigned.empty()) {
            const std::uint32_t slot_id = next_interactive_slot_id++;
            return ViewNode::CreateInteractivePlaceholder(slot_id);
        }
        if (assigned.size() == 1U) {
            return assigned.front();
        }
        const LayoutMode overflow_mode = inherited_axis == LayoutMode::SplitHorizontal
                                             ? LayoutMode::SplitVertical
                                             : LayoutMode::SplitHorizontal;
        return BuildOverflowSubtree(assigned, 0U, assigned.size(), overflow_mode);
    }

    const LayoutMode mode = TemplateAxisToLayoutMode(desc.axis);
    auto container = std::make_shared<ContainerNode>(mode);
    auto first =
        BuildTemplateSubtree(nodes, desc.first_child, slot_views, next_interactive_slot_id, mode);
    auto second =
        BuildTemplateSubtree(nodes, desc.second_child, slot_views, next_interactive_slot_id, mode);
    AssignPairFractions(mode, desc.ratio, first, second);
    container->AddChild(std::move(first));
    container->AddChild(std::move(second));
    return container;
}

} // namespace

std::shared_ptr<ViewNode>
TreeEngine::FindFirstInteractivePlaceholder(const std::shared_ptr<WorkspaceNode> &ws) const
{
    if (!ws) {
        return nullptr;
    }

    std::vector<std::shared_ptr<TreeNode>> views;
    ws->CollectViews(views);
    for (const auto &node : views) {
        auto view = std::dynamic_pointer_cast<ViewNode>(node);
        if (view && view->IsInteractivePlaceholder()) {
            return view;
        }
    }
    return nullptr;
}

bool TreeEngine::ApplyLayoutTemplate(std::uint64_t source_node_id,
                                     const contracts::LayoutTemplate &tmpl,
                                     std::uint32_t target_slot_index)
{
    if (!active_workspace_ || !contracts::ValidateLayoutTemplate(tmpl) ||
        target_slot_index >= tmpl.slot_count) {
        return false;
    }

    auto root = active_workspace_->GetRootContainer();
    if (!root) {
        return false;
    }

    std::vector<std::shared_ptr<TreeNode>> all_nodes;
    active_workspace_->CollectViews(all_nodes);

    std::shared_ptr<ViewNode> source_view;
    std::vector<std::shared_ptr<ViewNode>> others;
    for (const auto &node : all_nodes) {
        auto view = std::dynamic_pointer_cast<ViewNode>(node);
        if (!view || !view->GetWindow()) {
            continue;
        }
        if (view->GetNodeId() == source_node_id) {
            source_view = view;
        } else {
            others.push_back(view);
        }
    }

    if (!source_view) {
        if (auto focused = std::dynamic_pointer_cast<ViewNode>(focused_node_.lock());
            focused && focused->GetWindow() && focused->GetWorkspace() == active_workspace_) {
            source_view = focused;
            std::erase(others, focused);
        } else if (!others.empty()) {
            source_view = others.front();
            others.erase(others.begin());
        }
    }

    std::vector<std::vector<std::shared_ptr<ViewNode>>> slot_views(tmpl.slot_count);
    if (source_view) {
        slot_views[target_slot_index].push_back(source_view);
    }

    std::vector<std::uint32_t> remaining_slots;
    remaining_slots.reserve(tmpl.slot_count);
    for (std::uint32_t s = 0U; s < tmpl.slot_count; ++s) {
        if (s != target_slot_index || !source_view) {
            remaining_slots.push_back(s);
        }
    }

    if (!others.empty() && !remaining_slots.empty()) {
        if (others.size() <= remaining_slots.size()) {
            for (std::size_t i = 0; i < others.size(); ++i) {
                slot_views[remaining_slots[i]].push_back(others[i]);
            }
        } else {
            const std::size_t single_slots = remaining_slots.size() - 1U;
            for (std::size_t i = 0; i < single_slots; ++i) {
                slot_views[remaining_slots[i]].push_back(others[i]);
            }
            const std::uint32_t overflow_slot = remaining_slots.back();
            for (std::size_t i = single_slots; i < others.size(); ++i) {
                slot_views[overflow_slot].push_back(others[i]);
            }
        }
    }

    const std::size_t estimated_extra = tmpl.nodes.size() + others.size() + 4U;
    if (!HasNodeCapacity(estimated_extra)) {
        return false;
    }

    ClearContainerChildren(root);

    const auto &root_desc = tmpl.nodes[0];
    if (!root_desc.is_split) {
        root->SetLayoutMode(LayoutMode::SplitHorizontal);
        auto child = BuildTemplateSubtree(tmpl.nodes, 0U, slot_views, next_interactive_slot_id_,
                                          LayoutMode::SplitHorizontal);
        child->SetFractions(1.0, 1.0);
        root->AddChild(std::move(child));
    } else {
        const LayoutMode root_mode = TemplateAxisToLayoutMode(root_desc.axis);
        root->SetLayoutMode(root_mode);
        auto first = BuildTemplateSubtree(tmpl.nodes, root_desc.first_child, slot_views,
                                          next_interactive_slot_id_, root_mode);
        auto second = BuildTemplateSubtree(tmpl.nodes, root_desc.second_child, slot_views,
                                           next_interactive_slot_id_, root_mode);
        AssignPairFractions(root_mode, root_desc.ratio, first, second);
        root->AddChild(std::move(first));
        root->AddChild(std::move(second));
    }

    active_workspace_->SetPreset(WorkspacePreset::AutoBsp);
    if (source_view) {
        SetFocus(source_view);
    }
    return true;
}

} // namespace prism::tree
