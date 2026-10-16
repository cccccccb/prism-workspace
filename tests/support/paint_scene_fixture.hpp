#pragma once
#include "prism/runtime/render_tree.hpp"

namespace prism::test_support {
inline runtime::RenderNode PaintNode(std::uint32_t index, contracts::LogicalRect bounds)
{
    runtime::RenderNode node;
    node.id = {index, 1};
    node.bounds = bounds;
    return node;
}

inline runtime::RenderTree PaintSceneFixture()
{
    using namespace contracts;
    using namespace runtime;
    RenderTree tree;
    tree.root = {0, 1};
    auto root = PaintNode(0, {0, 0, 192, 128});
    root.clip = true;
    root.clip_radius = 9;
    root.visuals = prism::runtime::VisualContent(
        {ShadowVisual{9, 2, 1, {0, 0, 0, 100}, false}, RoundedRectVisual{9, {24, 34, 51, 255}},
         ShadowVisual{9, 1.5, 1, {255, 255, 255, 50}, true},
         BorderVisual{9, 1, {192, 207, 224, 150}}});
    root.children = {{1, 1}, {3, 1}};
    auto group = PaintNode(1, {8, 8, 176, 112});
    group.presentation_scope = true;
    group.presentation.opacity = .72;
    group.visuals = prism::runtime::VisualContent({RoundedRectVisual{6, {86, 146, 212, 190}}});
    group.children = {{2, 1}, {4, 1}, {5, 1}};
    auto text = PaintNode(2, {16, 13, 80, 26});
    text.visuals = prism::runtime::VisualContent(
        {TextVisual{{{{36, {0, 18}}, {37, {13, 18}}}, 26, 22}, 20, {241, 245, 252, 240}}});
    auto panel = PaintNode(3, {70, 42, 108, 76});
    panel.clip = true;
    panel.clip_radius = 8;
    panel.contour = std::make_shared<const Contour>(
        Contour{{{70, 51}, {116, 51}, {124, 42}, {132, 51}, {178, 51}, {178, 118}, {70, 118}}});
    panel.visuals = prism::runtime::VisualContent(
        {ShadowVisual{8, 2.5, 2, {0, 0, 0, 120}, false}, RoundedRectVisual{8, {220, 231, 242, 180}},
         ShadowVisual{8, 1.5, 1, {255, 255, 255, 70}, true},
         BorderVisual{8, 1.5, {120, 150, 180, 200}}});
    auto image = PaintNode(4, {14, 47, 34, 28});
    image.visuals = prism::runtime::VisualContent({ImageVisual{{2}, ImageFit::Cover}});
    auto overlapping = PaintNode(5, {34, 64, 56, 36});
    overlapping.visuals =
        prism::runtime::VisualContent({RoundedRectVisual{6, {233, 78, 108, 180}}});
    tree.nodes = {root, group, text, panel, image, overlapping};
    return tree;
}
} // namespace prism::test_support
