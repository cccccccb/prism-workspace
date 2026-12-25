#pragma once

#include "prism/tree/tree_container.hpp"
#include <string>

namespace prism::tree {

struct MinimizedAnchor {
    std::uint64_t sibling_node_id{0U};
    LayoutMode parent_mode{LayoutMode::SplitHorizontal};
    bool was_first_child{false};
    double fraction{0.5};
};

struct MinimizedEntry {
    std::uint64_t node_id{0U};
    std::shared_ptr<wm::Window> window;
    MinimizedAnchor anchor{};
};

class WorkspaceNode : public TreeNode {
public:
    WorkspaceNode(int id, std::string name);

    int GetId() const
    {
        return id_;
    }

    const std::string &GetName() const
    {
        return name_;
    }

    bool IsActive() const
    {
        return is_active_;
    }

    std::shared_ptr<ContainerNode> GetRootContainer() const
    {
        return root_container_;
    }

    WorkspacePreset GetPreset() const noexcept
    {
        return preset_;
    }

    void SetPreset(WorkspacePreset preset)
    {
        if (preset_ == preset) {
            return;
        }
        preset_ = preset;
        MarkTopologyChanged();
    }

    const std::string &GetPresetId() const noexcept
    {
        return preset_id_;
    }

    void SetPresetId(std::string preset_id)
    {
        if (preset_id_ == preset_id) {
            return;
        }
        preset_id_ = std::move(preset_id);
        MarkTopologyChanged();
    }

    // Arrange the entire workspace subtree
    void Arrange(const core::Rect &screen_area, int inner_gap, int outer_gap, bool smart_gaps,
                 float header_height);

    // Count all views in this workspace
    size_t GetViewCount();

    const std::vector<MinimizedEntry> &GetMinimizedViews() const noexcept
    {
        return minimized_views_;
    }

    size_t GetMinimizedCount() const noexcept
    {
        return minimized_views_.size();
    }

    ipc::TreeNodeMessage ToMessage(bool is_focused = false) const override;
    std::string ToJson(bool is_focused = false) const override;

private:
    friend class TreeEngine;

    void SetActive(bool active)
    {
        if (is_active_ == active) {
            return;
        }
        is_active_ = active;
        MarkLayoutChanged();
        MarkFocusChanged();
    }

    int id_{1};
    std::string name_{"1"};
    bool is_active_{false};
    WorkspacePreset preset_{WorkspacePreset::AutoBsp};
    std::string preset_id_;
    std::shared_ptr<ContainerNode> root_container_;
    std::vector<MinimizedEntry> minimized_views_;
};

} // namespace prism::tree
