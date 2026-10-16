#pragma once
#include "prism/runtime/scene.hpp"

namespace prism::runtime {
// Per-validation scratch data. IDs belong to the candidate; no borrowed owners
// or caches survive publication. A step visits one slot, graph edge or root child.
struct Scene::GlobalValidation {
    enum class Phase { Index, MenuRows, MenuGraph, Floating, Popup, Tooltip, Contents, Done };

    struct Action {
        contracts::NodeId node;
        std::size_t count{};
    };

    Phase phase{Phase::Index};
    bool popups{true}, tooltips{true}, floating{}, unwinding{};
    std::size_t cursor{};
    std::map<std::string, Action, std::less<>> actions;
    std::map<std::uint32_t, contracts::NodeId> popup_owners;
    std::set<std::uint32_t> back_entries;
    std::map<std::uint32_t, unsigned> graph_colors;
    std::vector<contracts::NodeId> graph_path;
    contracts::NodeId graph_node;
    std::set<std::string> popup_anchors, tooltip_anchors;
    std::map<std::uint32_t, std::size_t> tooltip_bytes;
};
} // namespace prism::runtime
