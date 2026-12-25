#include "prism/tree/tree_engine.hpp"

#include "prism/wm/window.hpp"

#include <algorithm>
#include <vector>

namespace prism::tree {
namespace {

std::shared_ptr<ViewNode> FindPlaceholderBySlot(const std::shared_ptr<WorkspaceNode> &ws,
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

void PruneAfterDetach(const std::shared_ptr<TreeNode> &parent,
                      const std::shared_ptr<WorkspaceNode> &workspace)
{
    auto cur = parent;
    std::shared_ptr<ContainerNode> surviving;
    while (cur && cur->type == NodeType::Container) {
        auto con = std::dynamic_pointer_cast<ContainerNode>(cur);
        auto next_p = cur->GetParent();
        if (con && workspace && con != workspace->GetRootContainer()) {
            if (!con->AutoPrune()) {
                surviving = con;
                break;
            }
        } else if (con) {
            surviving = con;
            break;
        }
        cur = next_p;
    }

    if (surviving) {
        surviving->NormalizeFractions();
    } else if (auto con = std::dynamic_pointer_cast<ContainerNode>(parent)) {
        con->NormalizeFractions();
    }
}

void AttachNextToSibling(const std::shared_ptr<ViewNode> &restored,
                         const std::shared_ptr<TreeNode> &sibling, const MinimizedAnchor &anchor,
                         bool can_fission)
{
    auto parent_con = sibling->GetParentContainer();
    if (!parent_con) {
        return;
    }

    const LayoutMode desired = anchor.parent_mode == LayoutMode::SplitVertical
                                   ? LayoutMode::SplitVertical
                                   : LayoutMode::SplitHorizontal;
    if (parent_con->GetLayoutMode() == desired || !can_fission) {
        const int sib_idx = parent_con->GetChildIndex(sibling);
        const int insert_idx = anchor.was_first_child ? sib_idx : sib_idx + 1;
        parent_con->AddChild(restored, insert_idx);
        parent_con->NormalizeFractions();
        return;
    }

    auto fission = std::make_shared<ContainerNode>(desired);
    fission->SetFractions(sibling->GetWidthFraction(), sibling->GetHeightFraction());
    parent_con->ReplaceChild(sibling, fission);

    const double frac = std::clamp(anchor.fraction, 0.15, 0.85);
    const double other = 1.0 - frac;
    if (anchor.was_first_child) {
        fission->AddChild(restored);
        fission->AddChild(sibling);
    } else {
        fission->AddChild(sibling);
        fission->AddChild(restored);
    }
    if (desired == LayoutMode::SplitHorizontal) {
        restored->SetFractions(frac, 1.0);
        sibling->SetFractions(other, 1.0);
    } else {
        restored->SetFractions(1.0, frac);
        sibling->SetFractions(1.0, other);
    }
    parent_con->NormalizeFractions();
}

} // namespace

bool TreeEngine::MinimizeWindow(const std::shared_ptr<wm::Window> &win)
{
    if (!win) {
        return false;
    }

    auto view = FindViewForWindow(win);
    if (!view) {
        return false;
    }

    auto parent = view->GetParent();
    auto workspace = view->GetWorkspace();
    if (!parent || !workspace) {
        return false;
    }

    MinimizedAnchor anchor{};
    if (auto parent_con = view->GetParentContainer()) {
        anchor.parent_mode = parent_con->GetLayoutMode();
        const int idx = parent_con->GetChildIndex(view);
        anchor.was_first_child = (idx == 0);
        anchor.fraction = anchor.parent_mode == LayoutMode::SplitVertical
                              ? view->GetHeightFraction()
                              : view->GetWidthFraction();
        if (anchor.fraction <= 0.05 || anchor.fraction >= 0.95) {
            anchor.fraction = 0.5;
        }
        const auto &siblings = parent_con->GetChildren();
        if (siblings.size() > 1U && idx >= 0) {
            const std::size_t neighbor =
                idx > 0 ? static_cast<std::size_t>(idx - 1) : static_cast<std::size_t>(idx + 1);
            if (neighbor < siblings.size() && siblings[neighbor]) {
                anchor.sibling_node_id = siblings[neighbor]->GetNodeId();
            }
        }
    }

    const bool was_focused = (focused_node_.lock() == view);
    if (workspace->focused_inactive_child.lock() == view) {
        workspace->focused_inactive_child.reset();
    }

    workspace->minimized_views_.push_back({view->GetNodeId(), win, anchor});
    parent->RemoveChild(view);
    PruneAfterDetach(parent, workspace);

    ++revisions_->topology;
    ++revisions_->layout;
    ++revisions_->focus;

    if (was_focused && active_workspace_) {
        std::vector<std::shared_ptr<TreeNode>> remaining;
        active_workspace_->CollectViews(remaining);
        std::shared_ptr<TreeNode> next_focus;
        for (auto it = remaining.rbegin(); it != remaining.rend(); ++it) {
            if ((*it)->GetWindow()) {
                next_focus = *it;
                break;
            }
        }
        SetFocus(next_focus);
    }

    return true;
}

std::shared_ptr<ViewNode> TreeEngine::RestoreWindow(std::uint64_t node_id,
                                                    std::uint32_t target_slot_id)
{
    if (node_id == 0U) {
        return nullptr;
    }

    std::shared_ptr<WorkspaceNode> owner_ws;
    std::size_t entry_index = 0U;
    bool found = false;
    for (const auto &ws : workspaces_) {
        for (std::size_t i = 0; i < ws->minimized_views_.size(); ++i) {
            if (ws->minimized_views_[i].node_id == node_id) {
                owner_ws = ws;
                entry_index = i;
                found = true;
                break;
            }
        }
        if (found) {
            break;
        }
    }
    if (!found || !owner_ws) {
        return nullptr;
    }

    if (!HasNodeCapacity(1U)) {
        return nullptr;
    }

    MinimizedEntry entry = owner_ws->minimized_views_[entry_index];
    owner_ws->minimized_views_.erase(owner_ws->minimized_views_.begin() +
                                     static_cast<std::ptrdiff_t>(entry_index));

    if (owner_ws != active_workspace_) {
        SwitchWorkspace(owner_ws->GetName());
    }

    auto restored = std::make_shared<ViewNode>(entry.window, entry.node_id);

    // 1. Explicit target slot requested (e.g. from Interactive Empty Slot Snap Assist).
    if (target_slot_id != 0U) {
        if (auto placeholder = FindPlaceholderBySlot(owner_ws, target_slot_id)) {
            if (auto parent = placeholder->GetParent()) {
                restored->SetFractions(placeholder->GetWidthFraction(),
                                       placeholder->GetHeightFraction());
                parent->ReplaceChild(placeholder, restored);
                SetFocus(restored);
                return restored;
            }
        }
    }

    // 2. Restore next to original sibling anchor if still alive in this workspace.
    if (entry.anchor.sibling_node_id != 0U) {
        auto sibling = FindNodeById(entry.anchor.sibling_node_id);
        if (sibling && sibling->GetWorkspace() == owner_ws) {
            AttachNextToSibling(restored, sibling, entry.anchor, HasNodeCapacity(2U));
            SetFocus(restored);
            return restored;
        }
    }

    // 3. Otherwise claim an interactive empty slot if one exists on this workspace.
    if (auto empty_slot = FindFirstInteractivePlaceholder(owner_ws)) {
        if (auto parent = empty_slot->GetParent()) {
            restored->SetFractions(empty_slot->GetWidthFraction(), empty_slot->GetHeightFraction());
            parent->ReplaceChild(empty_slot, restored);
            SetFocus(restored);
            return restored;
        }
    }

    // 4. Fallback: append cleanly into workspace root container.
    auto root = owner_ws->GetRootContainer();
    if (!root->HasChildren()) {
        root->SetLayoutMode(LayoutMode::SplitHorizontal);
    }
    root->AddChild(restored);
    root->NormalizeFractions();
    SetFocus(restored);
    return restored;
}

std::shared_ptr<wm::Window> TreeEngine::FindMinimizedWindow(std::uint64_t node_id) const
{
    if (node_id == 0U) {
        return nullptr;
    }
    for (const auto &ws : workspaces_) {
        for (const auto &entry : ws->minimized_views_) {
            if (entry.node_id == node_id) {
                return entry.window;
            }
        }
    }
    return nullptr;
}

std::uint64_t TreeEngine::FindNodeIdForWindow(const std::shared_ptr<wm::Window> &win) const
{
    if (!win) {
        return 0U;
    }
    if (const auto view = FindViewForWindow(win)) {
        return view->GetNodeId();
    }
    for (const auto &ws : workspaces_) {
        for (const auto &entry : ws->minimized_views_) {
            if (entry.window == win) {
                return entry.node_id;
            }
        }
    }
    return 0U;
}

bool TreeEngine::IsWindowMinimized(const std::shared_ptr<wm::Window> &win) const
{
    if (!win) {
        return false;
    }
    for (const auto &ws : workspaces_) {
        for (const auto &entry : ws->minimized_views_) {
            if (entry.window == win) {
                return true;
            }
        }
    }
    return false;
}

} // namespace prism::tree
