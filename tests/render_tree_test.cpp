#include "../prism/runtime/paint_builder_state_p.hpp"
#include "prism/contracts/display_list_validation.hpp"
#include "prism/runtime/display_list_builder.hpp"
#include "prism/runtime/layout_engine.hpp"
#include "prism/runtime/render_tree.hpp"
#include "support/paint_commands.hpp"
#include <cassert>
#include <chrono>
#include <limits>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <variant>

namespace {
prism::runtime::ShapedText LayoutShape(std::string_view text, double)
{
    return {{}, static_cast<double>(text.size() * 10), 10};
}

prism::runtime::SceneSnapshot LayoutFixture()
{
    using namespace prism::runtime;
    SceneSnapshot snapshot;
    snapshot.root = {0, 1};
    snapshot.nodes.resize(4);
    for (std::uint32_t i = 0; i < snapshot.nodes.size(); ++i) {
        auto &node = snapshot.nodes[i];
        node.id = {i, 1};
        node.parent = i ? snapshot.root : prism::contracts::NodeId{};
        node.style.line_height = 0;
    }
    auto &root = snapshot.nodes[0];
    root.kind = Kind::Row;
    root.style.padding = 2;
    root.style.spacing = 3;
    root.style.align = "start";
    root.children = {{1, 1}, {2, 1}, {3, 1}};
    snapshot.nodes[1].kind = Kind::Text;
    snapshot.nodes[1].text = "ab";
    snapshot.nodes[2].kind = Kind::Text;
    snapshot.nodes[2].text = "cdef";
    snapshot.nodes[3].kind = Kind::Text;
    snapshot.nodes[3].text = "invisible";
    snapshot.nodes[3].style.visible = false;
    return snapshot;
}

void FinishLayout(prism::runtime::LayoutWork &work)
{
    const auto forever = std::chrono::steady_clock::time_point::max();
    std::size_t turns{};
    while (!work.Ready()) {
        const auto before = work.CompletedWork();
        assert(!work.Advance(LayoutShape, 0, forever));
        assert(!work.Advance(LayoutShape, 2, std::chrono::steady_clock::now()));
        assert(work.CompletedWork() == before);
        work.Advance(LayoutShape, 2, forever);
        assert(work.CompletedWork() > before && work.CompletedWork() <= before + 2);
        assert(++turns < 1000);
    }
}

void CheckLayoutWork()
{
    using namespace prism;
    using namespace prism::runtime;
    auto snapshot = LayoutFixture();
    LayoutWork work(snapshot, {200, 80});
    FinishLayout(work);
    assert(work.CompletedWork() > snapshot.nodes.size());
    assert((snapshot.nodes[0].intrinsic_size == contracts::LogicalSize{67, 14}));
    assert((snapshot.nodes[1].bounds == contracts::LogicalRect{2, 2, 20, 10}));
    assert((snapshot.nodes[2].bounds == contracts::LogicalRect{25, 2, 40, 10}));
    assert(snapshot.nodes[3].bounds == contracts::LogicalRect{});

    auto subtree = LayoutFixture();
    subtree.nodes[0].bounds = {9, 8, 7, 6};
    LayoutWork local(subtree, {1, 1}, {30, 40, 80, 20});
    FinishLayout(local);
    assert((subtree.nodes[0].bounds == contracts::LogicalRect{9, 8, 7, 6}));
    assert((subtree.nodes[1].bounds == contracts::LogicalRect{30, 40, 80, 20}));
    assert(subtree.nodes[2].bounds == contracts::LogicalRect{});

    auto scroll = LayoutFixture();
    scroll.nodes[0].kind = Kind::ScrollView;
    scroll.nodes[0].children = {{1, 1}};
    scroll.nodes[0].scroll_offset = 100;
    scroll.nodes[1].kind = Kind::Box;
    scroll.nodes[1].style.height = 120;
    LayoutWork scrolling(scroll, {100, 50});
    FinishLayout(scrolling);
    assert(scroll.nodes[0].scroll_content_height == 120);
    assert(scroll.nodes[0].scroll_offset == 70);
    assert((scroll.nodes[1].bounds == contracts::LogicalRect{0, -70, 100, 120}));
}

void CheckFloatingLayoutWork()
{
    using namespace prism;
    using namespace prism::runtime;
    auto snapshot = LayoutFixture();
    snapshot.nodes[0].kind = Kind::Box;
    snapshot.nodes[0].style.padding = 0;
    snapshot.nodes[1].style.width = 30;
    snapshot.nodes[1].style.height = 10;
    snapshot.nodes[2].kind = Kind::Popup;
    snapshot.nodes[2].popup_anchor = {1, 1};
    snapshot.nodes[2].style.width = 60;
    snapshot.nodes[2].style.height = 20;
    snapshot.nodes[3].kind = Kind::Tooltip;
    snapshot.nodes[3].style.visible = true;
    snapshot.nodes[3].tooltip_anchor = {1, 1};
    snapshot.nodes[3].style.width = 80;
    snapshot.nodes[3].style.height = 30;
    snapshot.nodes[3].children = {{4, 1}};
    SnapshotNode text;
    text.id = {4, 1};
    text.parent = {3, 1};
    text.kind = Kind::Text;
    text.text = "tip";
    text.style.line_height = 0;
    snapshot.nodes.push_back(text);
    LayoutWork work(snapshot, {200, 100});
    FinishLayout(work);
    assert(snapshot.nodes[2].popup_placement);
    assert(snapshot.nodes[2].bounds.width == 60);
    assert(snapshot.nodes[3].style.visible && snapshot.nodes[3].bounds.width == 80);
    assert(snapshot.nodes[4].bounds.y >= snapshot.nodes[3].bounds.y);

    snapshot.nodes[4].text = std::string(20, 'x');
    LayoutWork overflow(snapshot, {200, 100});
    FinishLayout(overflow);
    assert(!snapshot.nodes[3].style.visible);
    assert(snapshot.nodes[3].bounds == contracts::LogicalRect{});
}

prism::runtime::ShapedText InvalidLayoutShape(std::string_view, double)
{
    return {{}, std::numeric_limits<double>::quiet_NaN(), 10};
}

void CheckFailedLayoutWork()
{
    auto snapshot = LayoutFixture();
    prism::runtime::LayoutWork work(snapshot, {200, 100});
    const auto forever = std::chrono::steady_clock::time_point::max();
    bool rejected = false;
    try {
        work.Advance(InvalidLayoutShape, 100, forever);
    } catch (const std::invalid_argument &) {
        rejected = true;
    }
    assert(rejected && !work.Ready());
    rejected = false;
    try {
        work.Advance(LayoutShape, 100, forever);
    } catch (const std::logic_error &) {
        rejected = true;
    }
    assert(rejected);
}

void CheckContourReplay()
{
    using namespace prism;
    const contracts::Contour contour{{{10, 20}, {70, 20}, {70, 40}, {40, 40}, {40, 80}, {10, 80}}};
    runtime::SceneSnapshot snapshot;
    snapshot.root = {0, 1};
    snapshot.controls.hover = {255, 255, 255, 80};
    snapshot.controls.focus = {20, 100, 240, 255};
    snapshot.controls.focus_width = 2;

    runtime::SnapshotNode root;
    root.id = snapshot.root;
    root.bounds = {10, 20, 60, 60};
    root.contour = std::make_shared<const contracts::Contour>(contour);
    root.style.background = {10, 20, 30, 255};
    root.style.radius = 900;
    root.style.clip = true;
    root.style.shadow_blur = 6;
    root.style.shadow_y = 3;
    root.style.shadow_color = {0, 0, 0, 80};
    root.style.inner_shadow_blur = 2;
    root.style.inner_shadow_y = -1;
    root.style.inner_shadow_color = {0, 0, 0, 40};
    root.style.border_width = 1;
    root.style.border_color = {255, 255, 255, 120};
    root.interaction.hovered = true;
    root.interaction.focusVisible = true;
    root.children = {{1, 1}};
    runtime::SnapshotNode child;
    child.id = {1, 1};
    child.bounds = {15, 25, 20, 20};
    child.style.background = {200, 100, 50, 255};
    snapshot.nodes = {root, child};

    const auto tree = runtime::RenderTreeBuilder::Build(snapshot);
    assert(tree.Get(root.id).contour == snapshot.Get(root.id).contour);
    assert(tree.Get(root.id).clip_radius == 0);
    const auto list =
        prism::tests::ExpandedPaintList(runtime::DisplayListBuilder::Build(tree, {1}, {}, 1));
    contracts::ValidateDisplayList(list);
    assert(list.commands.size() == 9);
    const auto &outer = std::get<contracts::ContourShadow>(list.commands[0]);
    assert(outer.contour == contour && !outer.inset && outer.offset_y == 3);
    assert(std::get<contracts::PushClipContour>(list.commands[1]).contour == contour);
    assert(std::get<contracts::FillContour>(list.commands[2]).contour == contour);
    const auto &hover = std::get<contracts::FillContour>(list.commands[3]);
    assert(hover.contour == contour && hover.color == snapshot.controls.hover);
    assert(std::holds_alternative<contracts::FillRect>(list.commands[4]));
    const auto &inner = std::get<contracts::ContourShadow>(list.commands[5]);
    assert(inner.contour == contour && inner.inset && inner.offset_y == -1);
    assert(std::get<contracts::StrokeContour>(list.commands[6]).contour == contour);
    const auto &focus = std::get<contracts::StrokeContour>(list.commands[7]);
    assert(focus.contour == contour && focus.width == snapshot.controls.focus_width);
    assert(std::holds_alternative<contracts::PopClip>(list.commands[8]));

    snapshot.Get(root.id).contour = std::make_shared<const contracts::Contour>(contour);
    const auto same = runtime::RenderTreeBuilder::Build(snapshot, &tree);
    assert(same.Get(root.id).render_generation == tree.Get(root.id).render_generation);
    assert(same.Get(root.id).contour == snapshot.Get(root.id).contour);

    const contracts::Contour changed{{{10, 20}, {70, 20}, {70, 50}, {30, 50}, {30, 80}, {10, 80}}};
    snapshot.Get(root.id).contour = std::make_shared<const contracts::Contour>(changed);
    const auto next = runtime::RenderTreeBuilder::Build(snapshot, &same);
    assert(next.Get(root.id).render_generation == same.Get(root.id).render_generation + 1);
    const auto changed_list =
        prism::tests::ExpandedPaintList(runtime::DisplayListBuilder::Build(next, {1}, {}, 2));
    contracts::ValidateDisplayList(changed_list);
    assert(std::get<contracts::FillContour>(changed_list.commands[2]).contour == changed);
    assert(std::get<contracts::FillContour>(list.commands[2]).contour == contour);

    snapshot.Get(root.id).style.clip = false;
    ++snapshot.Get(root.id).revision;
    const auto unclipped = runtime::RenderTreeBuilder::Build(snapshot, &next);
    const auto unclipped_list =
        prism::tests::ExpandedPaintList(runtime::DisplayListBuilder::Build(unclipped, {1}, {}, 3));
    assert(!unclipped.Get(root.id).clip && unclipped_list.commands.size() == 7);
    assert(std::holds_alternative<contracts::ContourShadow>(unclipped_list.commands[0]));

    snapshot.Get(root.id).contour.reset();
    const auto rounded = runtime::RenderTreeBuilder::Build(snapshot, &unclipped);
    assert(rounded.Get(root.id).render_generation == unclipped.Get(root.id).render_generation + 1);
    assert(rounded.Get(root.id).clip_radius == 30);
    const auto rounded_list =
        prism::tests::ExpandedPaintList(runtime::DisplayListBuilder::Build(rounded, {1}, {}, 4));
    assert(std::get<contracts::RoundedRectShadow>(rounded_list.commands[0]).radius == 30);
}

void CheckSharedVisualPayload()
{
    using namespace prism;
    using namespace runtime;
    static_assert(std::is_same_v<decltype(std::declval<VisualContent &>().Values()),
                                 std::span<const Visual>>);
    TextVisual text{{{{42, {0, 12}}}, 10, 16}, 16, {10, 20, 30, 255}};
    TextSelectionVisual selection{{{1, 2, 3, 4}}, {20, 30, 40, 55}};
    VisualContent retained;
    const Visual *address{};
    const contracts::GlyphPlacement *glyphs{};
    {
        VisualContent original({text, selection});
        address = original.Values().data();
        glyphs = std::get<TextVisual>(original.Values()[0]).shaped.glyphs.data();
        retained = original;
        assert(retained.Values().data() == address);
        assert(std::get<TextVisual>(retained.Values()[0]).shaped.glyphs.data() == glyphs);
        assert(std::get<TextSelectionVisual>(retained.Values()[1]).rectangles.data() ==
               std::get<TextSelectionVisual>(original.Values()[1]).rectangles.data());
        original = VisualContent({RectVisual{{1, 2, 3, 255}}});
        assert(retained.Values().data() == address && retained.Values().size() == 2);
    }
    assert(std::get<TextVisual>(retained.Values()[0]).shaped.glyphs.data() == glyphs);
    VisualContent equal({text, selection});
    assert(equal.Values().data() != address && equal == retained);
    text.shaped.glyphs[0].glyph_index = 43;
    assert(!(VisualContent({text, selection}) == retained));
    assert(VisualContent{} == VisualContent(std::vector<Visual>{}));

    RenderNode node;
    node.id = {0, 1};
    node.bounds = {0, 0, 100, 40};
    node.visuals = retained;
    PaintBuilderState cache;
    cache.SetPrimitives(node, {7}, {});
    node.children = {{1, 1}, {2, 1}};
    node.presentation.opacity = 0.5;
    ++node.source_revision;
    assert(cache.MatchesPrimitives(node, {7}));
    node.visuals = equal;
    assert(cache.MatchesPrimitives(node, {7})); // Independent equal values still reuse primitives.
    node.visuals = VisualContent({text, selection});
    assert(!cache.MatchesPrimitives(node, {7}));
    node.visuals = retained;
    assert(!cache.MatchesPrimitives(node, {8}));
    node.bounds.width += 1;
    assert(!cache.MatchesPrimitives(node, {7}));
}

} // namespace

int main()
{
    CheckSharedVisualPayload();
    CheckContourReplay();
    CheckLayoutWork();
    CheckFloatingLayoutWork();
    CheckFailedLayoutWork();

    using namespace prism;
    runtime::SceneSnapshot snapshot;
    snapshot.root = {0, 1};
    runtime::SnapshotNode root;
    root.id = snapshot.root;
    root.kind = runtime::Kind::Box;
    root.style.background = {10, 20, 30, 255};
    root.style.clip = true;
    root.children.push_back({1, 1});
    runtime::SnapshotNode text;
    text.id = {1, 1};
    text.kind = runtime::Kind::Text;
    text.text = "A";
    snapshot.nodes = {root, text};
    runtime::LayoutEngine::Compute(snapshot, {100, 60}, [](std::string_view, double) {
        runtime::ShapedText result;
        result.glyphs.push_back({42, {0, 16}});
        result.width = 8;
        result.height = 20;
        return result;
    });
    assert(snapshot.Get({1, 1}).bounds.width == 100);
    auto first = runtime::RenderTreeBuilder::Build(snapshot);
    auto list = prism::tests::ExpandedPaintList(runtime::DisplayListBuilder::Build(
        first, contracts::WindowId{1}, contracts::ResourceId{7}, 1));
    assert(list.commands.size() == 4);
    assert(std::holds_alternative<contracts::PushClipRect>(list.commands[0]));
    assert(std::holds_alternative<contracts::FillRect>(list.commands[1]));
    auto *run = std::get_if<contracts::DrawGlyphRun>(&list.commands[2]);
    assert(run && run->font.value == 7 && run->glyphs[0].glyph_index == 42);
    assert(std::holds_alternative<contracts::PopClip>(list.commands[3]));
    auto same = runtime::RenderTreeBuilder::Build(snapshot, &first);
    assert(same.Get({0, 1}).render_generation == 1);
    assert(same.Get({1, 1}).render_generation == 1);
    const auto first_visuals = first.Get({1, 1}).visuals.Values();
    assert(same.Get({1, 1}).visuals.Values().data() == first_visuals.data());
    assert(
        std::get<runtime::TextVisual>(same.Get({1, 1}).visuals.Values()[0]).shaped.glyphs.data() ==
        std::get<runtime::TextVisual>(first_visuals[0]).shaped.glyphs.data());
    snapshot.Get({0, 1}).style.background = {40, 50, 60, 255};
    ++snapshot.Get({0, 1}).revision;
    auto changed = runtime::RenderTreeBuilder::Build(snapshot, &same);
    assert(changed.Get({0, 1}).render_generation == 2);
    assert(changed.Get({1, 1}).render_generation == 1);

    runtime::SnapshotNode decoration;
    decoration.id = {2, 1};
    decoration.kind = runtime::Kind::Visual;
    decoration.bounds = {20, 10, 40, 20};
    decoration.style.background = {255, 0, 0, 255};
    decoration.presentation.scale_x = 1.5;
    decoration.presentation.translate_x = 3;
    decoration.presentation.opacity = 0.5;
    decoration.children = {{1, 1}};
    snapshot.nodes.push_back(decoration);
    snapshot.Get(snapshot.root).children = {decoration.id};
    ++snapshot.Get(snapshot.root).revision;
    const auto transformed = runtime::RenderTreeBuilder::Build(snapshot, &changed);
    const auto decorated = prism::tests::ExpandedPaintList(
        runtime::DisplayListBuilder::Build(transformed, {1}, {7}, 2));
    assert(decorated.commands.size() == 9);
    const auto &matrix = std::get<contracts::PushTransform>(decorated.commands[2]).values;
    assert(matrix[0] == 1.5 && matrix[2] == -17 && matrix[4] == 1 && matrix[5] == 0);
    assert(std::get<contracts::PushOpacity>(decorated.commands[3]).opacity == 0.5);
    assert(std::holds_alternative<contracts::DrawGlyphRun>(decorated.commands[5]));
    assert(std::holds_alternative<contracts::PopOpacity>(decorated.commands[6]));
    assert(std::holds_alternative<contracts::PopTransform>(decorated.commands[7]));

    snapshot.Get(decoration.id).presentation = {};
    const auto identity = runtime::RenderTreeBuilder::Build(snapshot, &transformed);
    const auto identity_list =
        prism::tests::ExpandedPaintList(runtime::DisplayListBuilder::Build(identity, {1}, {7}, 3));
    assert(identity_list.commands.size() == decorated.commands.size());
    assert(std::get<contracts::PushOpacity>(identity_list.commands[3]).opacity == 1);
    assert(identity.Get(decoration.id).render_generation ==
           transformed.Get(decoration.id).render_generation + 1);

    snapshot.Get(decoration.id).style.background.a = 0;
    ++snapshot.Get(decoration.id).revision;
    const auto clear_tree = runtime::RenderTreeBuilder::Build(snapshot, &identity);
    const auto clear_list = prism::tests::ExpandedPaintList(
        runtime::DisplayListBuilder::Build(clear_tree, {1}, {7}, 4));
    assert(clear_list.commands.size() == identity_list.commands.size());
    assert(std::get<contracts::FillRect>(clear_list.commands[4]).color.a == 0);

    auto &target = snapshot.Get(decoration.id);
    target.kind = runtime::Kind::InteractionTarget;
    target.style.background.a = 255;
    target.interaction.hovered = true;
    target.interaction.focusVisible = true;
    ++target.revision;
    snapshot.controls.hover = {255, 255, 255, 80};
    snapshot.controls.focus = {20, 100, 240, 255};
    snapshot.controls.focus_width = 2;
    const auto target_tree = runtime::RenderTreeBuilder::Build(snapshot, &identity);
    assert(!target_tree.Get(decoration.id).presentation_scope);
    assert(target_tree.Get(decoration.id).visuals.Values().size() == 1);
}
