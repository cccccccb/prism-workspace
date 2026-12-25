#pragma once

#include "prism/contracts/layout_control.hpp"
#include "prism/contracts/layout_template.hpp"
#include "prism/tree/tree_constraints.hpp"
#include "prism/tree/tree_layout_config.hpp"
#include "prism/tree/tree_snapshot.hpp"
#include "prism/tree/tree_workspace.hpp"
#include <functional>
#include <optional>
#include <string_view>
#include <unordered_map>

namespace prism::tree {

class TreeEngine {
public:
    TreeEngine();
    ~TreeEngine() = default;

    // Workspace Lifecycle
    std::shared_ptr<WorkspaceNode> GetOrCreateWorkspace(const std::string &name);
    bool SwitchWorkspace(const std::string &name);
    std::shared_ptr<WorkspaceNode> CreateNewWorkspace();
    bool RemoveWorkspace(const std::string &name);
    bool SwitchWorkspaceRelative(int delta, bool create_if_end = false);

    std::shared_ptr<WorkspaceNode> GetActiveWorkspace() const
    {
        return active_workspace_;
    }

    const std::vector<std::shared_ptr<WorkspaceNode>> &GetWorkspaces() const
    {
        return workspaces_;
    }

    // Window / View Insertion
    std::shared_ptr<ViewNode> InsertWindow(std::shared_ptr<wm::Window> win,
                                           Direction dir = Direction::Right,
                                           std::shared_ptr<TreeNode> target = nullptr);
    std::shared_ptr<ViewNode> InsertWindowAuto(std::shared_ptr<wm::Window> win);

    // Group into Tabbed / Stacked Container
    std::shared_ptr<ContainerNode> GroupTabbed(std::shared_ptr<TreeNode> target,
                                               std::shared_ptr<wm::Window> new_win);

    // Window Removal & Minimize Lifecycle
    bool RemoveWindow(const std::shared_ptr<wm::Window> &win);
    bool MinimizeWindow(const std::shared_ptr<wm::Window> &win);
    std::shared_ptr<ViewNode> RestoreWindow(std::uint64_t node_id,
                                            std::uint32_t target_slot_id = 0U);
    std::shared_ptr<wm::Window> FindMinimizedWindow(std::uint64_t node_id) const;
    std::uint64_t FindNodeIdForWindow(const std::shared_ptr<wm::Window> &win) const;
    bool IsWindowMinimized(const std::shared_ptr<wm::Window> &win) const;

    // Data-Driven BSP Layout Templates & Interactive Empty Slots
    bool ApplyLayoutTemplate(std::uint64_t source_node_id, const contracts::LayoutTemplate &tmpl,
                             std::uint32_t target_slot_index);
    std::shared_ptr<ViewNode>
    FindFirstInteractivePlaceholder(const std::shared_ptr<WorkspaceNode> &ws) const;

    // Tree Manipulation Operators
    bool SwapNodes(std::shared_ptr<TreeNode> a, std::shared_ptr<TreeNode> b);
    bool SwapFocusDirection(Direction dir);
    bool SetLayoutMode(std::shared_ptr<TreeNode> target, LayoutMode mode);
    bool SplitFocused(LayoutMode mode);
    bool MoveWindowToWorkspace(const std::shared_ptr<wm::Window> &win, const std::string &name);
    bool ApplyWorkspacePreset(WorkspacePreset preset);
    bool MoveNodeRelative(std::uint64_t source_id, std::uint64_t target_id, BlueprintDropZone zone);
    bool FlipContainerAxis(std::uint64_t boundary_or_container_id);
    bool SetBoundaryRatio(std::uint64_t boundary_id, double ratio, const TreeLayoutConfig &config);
    bool EqualizeWorkspace();

    // Declarative Preset Topology & Slot Placeholders
    bool ApplyDeclarativeTopology(const contracts::ApplyPresetTopology &topology);
    std::shared_ptr<ViewNode> BindWindowToSlot(std::shared_ptr<wm::Window> win,
                                               std::string_view target_workspace,
                                               std::uint32_t target_slot_id);
    bool ReleasePlaceholder(std::string_view workspace_name, std::uint32_t slot_id);
    bool CleanupExpiredPlaceholders(std::uint64_t now_ns);
    bool SetWorkspacePresetId(std::string_view workspace_name, std::string preset_id);

    // Focus & Navigation
    void SetFocus(std::shared_ptr<TreeNode> node);
    void SetFocusedWindow(const std::shared_ptr<wm::Window> &win);

    std::shared_ptr<TreeNode> GetFocusedNode() const
    {
        return focused_node_.lock();
    }

    std::shared_ptr<wm::Window> GetFocusedWindow() const;
    bool MoveFocus(Direction dir);

    // Layout Calculation
    void Arrange(const core::Rect &screen_area, const TreeLayoutConfig &config);
    std::vector<std::pair<std::shared_ptr<wm::Window>, core::Rect>> GetCalculatedLayout() const;

    std::shared_ptr<const TreeSnapshot> CaptureSnapshot() const;

    TreeMinimumSize GetMinimumSize(const std::shared_ptr<TreeNode> &node,
                                   const TreeLayoutConfig &config) const;
    std::optional<BoundaryRange> GetBoundaryRange(std::uint64_t boundary,
                                                  const TreeLayoutConfig &config) const;
    std::optional<BoundaryFractions> CaptureBoundaryFractions(std::uint64_t boundary) const;

    // Mutate only this adjacent pair; callers arrange and publish the new target afterwards.
    bool ApplyBoundary(std::uint64_t boundary, double position, const TreeLayoutConfig &config);
    bool RestoreBoundaryFractions(const BoundaryFractions &saved,
                                  const BoundaryFractions &expected_current);

    // Sway / i3 JSON Tree Introspection (swaymsg -t get_tree)
    std::string DumpTreeJson() const;

    // Search helpers
    std::shared_ptr<ViewNode> FindViewForWindow(const std::shared_ptr<wm::Window> &win) const;
    std::shared_ptr<TreeNode> FindNodeById(std::uint64_t node_id) const;
    const wm::Window *FindWindowByNodeId(std::uint64_t node_id) const noexcept;

private:
    bool HasNodeCapacity(std::size_t additional) const;

    std::vector<std::shared_ptr<WorkspaceNode>> workspaces_;
    std::shared_ptr<WorkspaceNode> active_workspace_;
    std::weak_ptr<TreeNode> focused_node_;

    int next_workspace_id_{1};
    std::uint32_t next_interactive_slot_id_{1000U};
    std::shared_ptr<TreeRevisionState> revisions_{std::make_shared<TreeRevisionState>()};
    mutable std::shared_ptr<const TreeSnapshot> snapshot_;
};

} // namespace prism::tree
