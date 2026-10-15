#pragma once

#include "prism/runtime/render_tree.hpp"
#include "prism/runtime/subtree_paint.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace prism::test_support {

inline runtime::RenderTree PresentedSubtreeTree(const runtime::RenderTree &tree,
                                                contracts::NodeId subtree,
                                                const runtime::VisualPresentation &selected,
                                                const runtime::VisualPresentation &preceding)
{
    runtime::ValidatePaintPresentation(selected);
    runtime::ValidatePaintPresentation(preceding);
    const auto &root = tree.Get(tree.root);
    const auto &target = tree.Get(subtree);
    const auto position = std::find(root.children.begin(), root.children.end(), subtree);
    if (position == root.children.end()) {
        throw std::invalid_argument("Presented subtree must be a direct root child");
    }
    if (tree.nodes.size() > std::numeric_limits<std::uint32_t>::max() - 2) {
        throw std::length_error("Presentation scopes exceed render node identities");
    }

    auto result = tree;
    std::vector<contracts::NodeId> children;
    children.reserve(root.children.size() + 1);
    if (position != root.children.begin()) {
        runtime::RenderNode scope;
        scope.id = {static_cast<std::uint32_t>(result.nodes.size()), 1};
        scope.bounds = root.bounds;
        scope.presentation_scope = true;
        scope.presentation = preceding;
        scope.children.assign(root.children.begin(), position);
        children.push_back(scope.id);
        result.nodes.push_back(std::move(scope));
    }

    runtime::RenderNode scope;
    scope.id = {static_cast<std::uint32_t>(result.nodes.size()), 1};
    scope.bounds = target.bounds;
    scope.presentation_scope = true;
    scope.presentation = selected;
    scope.children = {subtree};
    children.push_back(scope.id);
    result.nodes.push_back(std::move(scope));
    children.insert(children.end(), position + 1, root.children.end());
    result.nodes[tree.root.index].children = std::move(children);
    return result;
}

inline contracts::DisplayList ComposeSubtreePaint(const contracts::DisplayList &body,
                                                  const runtime::SubtreePaint &paint,
                                                  const runtime::VisualPresentation &presentation)
{
    runtime::ValidatePaintPresentation(presentation);
    auto result = body;
    if (presentation.opacity == 0 || paint.commands.empty()) {
        return result;
    }

    result.commands.insert(result.commands.end(), paint.context_before.begin(),
                           paint.context_before.end());
    const bool pushed = runtime::PushPaintPresentation(result.commands, paint.bounds, presentation);
    result.commands.insert(result.commands.end(), paint.commands.begin(), paint.commands.end());
    runtime::PopPaintPresentation(result.commands, pushed);
    result.commands.insert(result.commands.end(), paint.context_after.begin(),
                           paint.context_after.end());
    return result;
}

} // namespace prism::test_support
