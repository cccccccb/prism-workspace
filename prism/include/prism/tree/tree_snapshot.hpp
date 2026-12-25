#pragma once

#include "prism/tree/tree_node.hpp"

namespace prism::tree {

// Tree identities are process-unique and are scoped by WM session on the wire.
// These values contain no mutable tree or Window pointers.
struct TreeNodeSnapshot {
    std::uint64_t id{0};
    std::uint64_t parent{0};
    std::uint64_t workspace{0};
    std::uint64_t active_child{0};
    NodeType type{NodeType::Container};
    LayoutMode layout{LayoutMode::None};
    core::Rect bounds{};
    double width_fraction{0};
    double height_fraction{0};
    bool placeholder{false};
    bool interactive_placeholder{false};
    std::uint32_t placeholder_slot_id{0U};
    std::string placeholder_app_id;
    std::vector<std::uint64_t> children;
};

struct TreeMinimizedSnapshot {
    std::uint64_t node_id{0};
    std::uint64_t workspace{0};
};

struct TreeWorkspaceSnapshot {
    std::uint64_t id{0};
    std::uint64_t root{0};
    std::string name;
    bool active{false};
    WorkspacePreset preset{WorkspacePreset::AutoBsp};
    std::string preset_id;
};

struct TreeBoundarySnapshot {
    std::uint64_t id{0};
    std::uint64_t parent{0};
    std::uint64_t workspace{0};
    std::uint64_t before{0};
    std::uint64_t after{0};
    LayoutMode axis{LayoutMode::None};
    core::Rect bounds{};
};

struct TreeSnapshot {
    std::uint64_t topology_revision{0};
    std::uint64_t layout_revision{0};
    std::uint64_t focus_revision{0};
    std::uint64_t active_workspace{0};
    std::uint64_t focused_node{0};
    std::vector<TreeWorkspaceSnapshot> workspaces;
    std::vector<TreeNodeSnapshot> nodes;
    std::vector<TreeBoundarySnapshot> boundaries;
    std::vector<TreeMinimizedSnapshot> minimized_views;
};

} // namespace prism::tree
