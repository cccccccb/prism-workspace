#include "prism/tree/tree_engine.hpp"

#include "prism/wm/window.hpp"

#include <algorithm>
#include <stdexcept>
#include <vector>

namespace prism::tree {
namespace {

LayoutMode ArrangementToLayoutMode(contracts::LayoutArrangement axis) noexcept
{
    return axis == contracts::LayoutArrangement::Vertical ? LayoutMode::SplitVertical
                                                          : LayoutMode::SplitHorizontal;
}

void ClearContainerSubtree(const std::shared_ptr<ContainerNode> &container)
{
    while (!container->GetChildren().empty()) {
        auto child = container->GetChildren().back();
        if (auto sub = std::dynamic_pointer_cast<ContainerNode>(child)) {
            ClearContainerSubtree(sub);
        }
        container->RemoveChild(child);
    }
}

void AssignSplitChildFractions(LayoutMode mode, double ratio,
                               const std::shared_ptr<TreeNode> &first,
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

std::shared_ptr<TreeNode>
BuildTopologySubtree(const std::vector<contracts::PresetTopologyNode> &nodes, std::uint32_t index,
                     std::uint64_t expires_ns)
{
    const auto &desc = nodes[index];
    if (!desc.is_split) {
        return ViewNode::CreatePlaceholder(desc.slot_id, desc.app_id, expires_ns);
    }

    const LayoutMode mode = ArrangementToLayoutMode(desc.axis);
    auto container = std::make_shared<ContainerNode>(mode);
    auto first = BuildTopologySubtree(nodes, desc.first_child, expires_ns);
    auto second = BuildTopologySubtree(nodes, desc.second_child, expires_ns);
    AssignSplitChildFractions(mode, desc.ratio, first, second);
    container->AddChild(std::move(first));
    container->AddChild(std::move(second));
    return container;
}

std::shared_ptr<WorkspaceNode>
FindWorkspaceByName(const std::vector<std::shared_ptr<WorkspaceNode>> &workspaces,
                    std::string_view name)
{
    for (const auto &ws : workspaces) {
        if (ws && ws->GetName() == name) {
            return ws;
        }
    }
    return nullptr;
}

std::shared_ptr<ViewNode> FindPlaceholderInWorkspace(const std::shared_ptr<WorkspaceNode> &ws,
                                                     std::uint32_t slot_id)
{
    if (!ws || slot_id == 0U) {
        return nullptr;
    }

    std::vector<std::shared_ptr<TreeNode>> views;
    ws->CollectViews(views);
    for (const auto &node : views) {
        auto view = std::dynamic_pointer_cast<ViewNode>(node);
        if (view && view->IsPlaceholder() && view->PlaceholderSlotId() == slot_id) {
            return view;
        }
    }
    return nullptr;
}

bool RemovePlaceholderNode(const std::shared_ptr<ViewNode> &placeholder)
{
    if (!placeholder || !placeholder->IsPlaceholder()) {
        return false;
    }

    auto parent = placeholder->GetParent();
    auto workspace = placeholder->GetWorkspace();
    if (!parent || !workspace) {
        return false;
    }

    if (!parent->RemoveChild(placeholder)) {
        return false;
    }

    auto cur = parent;
    std::shared_ptr<ContainerNode> surviving_container;
    while (cur && cur->type == NodeType::Container) {
        auto con = std::dynamic_pointer_cast<ContainerNode>(cur);
        auto next_p = cur->GetParent();
        if (con && con != workspace->GetRootContainer()) {
            if (!con->AutoPrune()) {
                surviving_container = con;
                break;
            }
        } else if (con) {
            surviving_container = con;
            break;
        }
        cur = next_p;
    }

    if (surviving_container) {
        surviving_container->NormalizeFractions();
    }
    if (workspace->GetViewCount() == 0U) {
        workspace->SetPresetId({});
    }
    return true;
}

} // namespace

bool TreeEngine::ApplyDeclarativeTopology(const contracts::ApplyPresetTopology &topology)
{
    try {
        contracts::ValidateApplyPresetTopology(topology);
    } catch (const std::exception &) {
        return false;
    }

    auto workspace = FindWorkspaceByName(workspaces_, topology.workspace_name);
    if (!workspace) {
        if (!HasNodeCapacity(topology.nodes.size() + 1U)) {
            return false;
        }
        workspace = GetOrCreateWorkspace(topology.workspace_name);
        if (!workspace) {
            return false;
        }
    }

    std::vector<std::shared_ptr<TreeNode>> existing_views;
    workspace->CollectViews(existing_views);
    for (const auto &v : existing_views) {
        if (v && v->GetWindow()) {
            return false;
        }
    }

    auto root = workspace->GetRootContainer();
    if (!root) {
        return false;
    }

    ClearContainerSubtree(root);
    if (!HasNodeCapacity(topology.nodes.size())) {
        return false;
    }

    const auto &root_desc = topology.nodes[0];
    if (!root_desc.is_split) {
        root->SetLayoutMode(LayoutMode::SplitHorizontal);
        auto leaf =
            ViewNode::CreatePlaceholder(root_desc.slot_id, root_desc.app_id, topology.expires_ns);
        leaf->SetFractions(1.0, 1.0);
        root->AddChild(std::move(leaf));
    } else {
        const LayoutMode mode = ArrangementToLayoutMode(root_desc.axis);
        root->SetLayoutMode(mode);
        auto first =
            BuildTopologySubtree(topology.nodes, root_desc.first_child, topology.expires_ns);
        auto second =
            BuildTopologySubtree(topology.nodes, root_desc.second_child, topology.expires_ns);
        AssignSplitChildFractions(mode, root_desc.ratio, first, second);
        root->AddChild(std::move(first));
        root->AddChild(std::move(second));
    }

    workspace->SetPreset(WorkspacePreset::AutoBsp);
    workspace->SetPresetId(topology.preset_id);
    return SwitchWorkspace(workspace->GetName());
}

std::shared_ptr<ViewNode> TreeEngine::BindWindowToSlot(std::shared_ptr<wm::Window> win,
                                                       std::string_view target_workspace,
                                                       std::uint32_t target_slot_id)
{
    if (!win) {
        return nullptr;
    }

    auto workspace =
        target_workspace.empty() ? nullptr : FindWorkspaceByName(workspaces_, target_workspace);
    if (workspace && target_slot_id != 0U) {
        if (auto placeholder = FindPlaceholderInWorkspace(workspace, target_slot_id)) {
            placeholder->BindWindow(std::move(win));
            if (workspace == active_workspace_) {
                SetFocus(placeholder);
            } else if (workspace->focused_inactive_child.expired()) {
                workspace->focused_inactive_child = placeholder;
            }
            return placeholder;
        }
    }

    if (workspace && workspace != active_workspace_) {
        if (!HasNodeCapacity(1)) {
            return nullptr;
        }
        auto view = std::make_shared<ViewNode>(std::move(win));
        auto root = workspace->GetRootContainer();
        root->AddChild(view);
        root->NormalizeFractions();
        if (workspace->focused_inactive_child.expired()) {
            workspace->focused_inactive_child = view;
        }
        return view;
    }

    return InsertWindowAuto(std::move(win));
}

bool TreeEngine::ReleasePlaceholder(std::string_view workspace_name, std::uint32_t slot_id)
{
    if (slot_id == 0U) {
        return false;
    }

    if (!workspace_name.empty()) {
        auto workspace = FindWorkspaceByName(workspaces_, workspace_name);
        auto placeholder = FindPlaceholderInWorkspace(workspace, slot_id);
        return RemovePlaceholderNode(placeholder);
    }

    for (const auto &ws : workspaces_) {
        if (auto placeholder = FindPlaceholderInWorkspace(ws, slot_id)) {
            return RemovePlaceholderNode(placeholder);
        }
    }
    return false;
}

bool TreeEngine::CleanupExpiredPlaceholders(std::uint64_t now_ns)
{
    std::vector<std::shared_ptr<ViewNode>> expired;
    std::vector<std::shared_ptr<TreeNode>> views;
    for (const auto &ws : workspaces_) {
        views.clear();
        ws->CollectViews(views);
        for (const auto &node : views) {
            auto view = std::dynamic_pointer_cast<ViewNode>(node);
            if (view && view->IsPlaceholder() && view->PlaceholderExpiresNs() != 0U &&
                view->PlaceholderExpiresNs() <= now_ns) {
                expired.push_back(std::move(view));
            }
        }
    }

    if (expired.empty()) {
        return false;
    }

    bool removed = false;
    for (const auto &placeholder : expired) {
        removed |= RemovePlaceholderNode(placeholder);
    }
    return removed;
}

bool TreeEngine::SetWorkspacePresetId(std::string_view workspace_name, std::string preset_id)
{
    if (workspace_name.empty() || preset_id.size() > 64U) {
        return false;
    }
    auto workspace = FindWorkspaceByName(workspaces_, workspace_name);
    if (!workspace) {
        return false;
    }
    if (workspace->GetPresetId() == preset_id) {
        return false;
    }
    workspace->SetPresetId(std::move(preset_id));
    return true;
}

} // namespace prism::tree
