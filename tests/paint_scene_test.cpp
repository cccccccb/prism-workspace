#include "prism/contracts/display_list_validation.hpp"
#include "prism/contracts/paint_content.hpp"
#include "prism/runtime/display_list_builder.hpp"
#include "support/paint_scene_fixture.hpp"
#include "support/reference_display_list_builder.hpp"
#include "support/region_transactions.hpp"
#include "support/subtree_paint_fixture.hpp"
#include <algorithm>
#include <cassert>
#include <iostream>
#include <variant>

namespace {
using namespace prism;
constexpr contracts::WindowId window{1};
constexpr contracts::ResourceId font{1};

std::shared_ptr<const contracts::PaintContent>
GlyphContent(std::span<const contracts::DrawCommand> commands)
{
    for (const auto &command : commands) {
        if (const auto *instance = std::get_if<contracts::PaintInstance>(&command)) {
            for (const auto &child : instance->content->commands) {
                if (std::holds_alternative<contracts::DrawGlyphRun>(child)) {
                    return instance->content;
                }
            }
            if (auto result = GlyphContent(instance->content->commands)) {
                return result;
            }
        }
    }
    return {};
}

void Equivalent(const contracts::DisplayList &graph, const contracts::DisplayList &reference)
{
    contracts::ValidateDisplayList(graph);
    const contracts::PaintCommandView view(graph);
    assert(view.Commands().size() == reference.commands.size());
    for (std::size_t i = 0; i < reference.commands.size(); ++i) {
        assert(*view.Commands()[i] == reference.commands[i]);
    }
}

void BudgetedPainter()
{
    auto tree = test_support::PaintSceneFixture();
    const auto reference = runtime::ReferenceDisplayListBuilder::Build(tree, window, font, 1);
    runtime::DisplayListBuildWork work(tree, window, font, 1);
    const auto forever = std::chrono::steady_clock::time_point::max();
    std::size_t turns{};
    while (!work.Ready()) {
        const auto before = work.CompletedWork();
        assert(!work.Advance(0, forever));
        assert(!work.Advance(1, std::chrono::steady_clock::now()));
        assert(work.CompletedWork() == before);
        work.Advance(1, forever);
        assert(work.CompletedWork() == before + 1);
        assert(++turns < 100000);
    }
    Equivalent(work.Take(), reference);
    for (std::size_t batch : {2, 7, 128, 1024}) {
        auto fresh = test_support::PaintSceneFixture();
        runtime::DisplayListBuildWork batched(fresh, window, font, 1);
        std::size_t batches{};
        while (!batched.Ready()) {
            const auto before = batched.CompletedWork();
            assert(!batched.Advance(batch, std::chrono::steady_clock::now()));
            assert(batched.CompletedWork() == before);
            batched.Advance(batch, forever);
            assert(batched.CompletedWork() > before);
            assert(batched.CompletedWork() - before <= batch);
            assert(++batches < 100000);
        }
        assert(batched.CompletedWork() == work.CompletedWork());
        Equivalent(batched.Take(), reference);
    }
    for (std::size_t budget : {1, 5, 20, 100}) {
        runtime::DisplayListBuildWork cancelled(tree, window, font, 2);
        cancelled.Advance(budget, forever);
    }
    Equivalent(runtime::DisplayListBuilder::Build(tree, window, font, 3), reference);
}

runtime::SceneSnapshot Snapshot()
{
    runtime::SceneSnapshot snapshot;
    snapshot.root = {0, 1};
    snapshot.nodes.resize(3);
    for (std::uint32_t i = 0; i < snapshot.nodes.size(); ++i) {
        auto &node = snapshot.nodes[i];
        node.id = {i, 1};
        node.bounds = {0, 0, 100, 70};
        node.revision = 1;
    }
    snapshot.nodes[0].children = {{1, 1}};
    snapshot.nodes[1].kind = runtime::Kind::Visual;
    snapshot.nodes[1].parent = {0, 1};
    snapshot.nodes[1].children = {{2, 1}};
    snapshot.nodes[2].kind = runtime::Kind::Text;
    snapshot.nodes[2].parent = {1, 1};
    snapshot.nodes[2].text = "A";
    snapshot.nodes[2].shaped = {{{36, {0, 18}}}, 14, 22};
    snapshot.nodes[2].style.foreground = {250, 250, 250, 255};
    return snapshot;
}

void Identities()
{
    auto snapshot = Snapshot();
    auto first_tree = runtime::RenderTreeBuilder::Build(snapshot);
    auto first = runtime::DisplayListBuilder::Build(first_tree, window, font, 1);
    const auto first_root = std::get<contracts::PaintInstance>(first.commands.front()).content;
    const auto glyphs = GlyphContent(first.commands);
    assert(glyphs);
    const auto *glyph_data =
        std::get<contracts::DrawGlyphRun>(glyphs->commands.front()).glyphs.data();

    for (auto &node : snapshot.nodes) {
        ++node.revision;
        node.interaction.enabled = false;
    }
    auto metadata_tree = runtime::RenderTreeBuilder::Build(snapshot, &first_tree);
    auto metadata = runtime::DisplayListBuilder::Build(metadata_tree, window, font, 2);
    assert(std::get<contracts::PaintInstance>(metadata.commands.front()).content == first_root);
    assert(GlyphContent(metadata.commands) == glyphs);
    assert(contracts::SamePaintCommands(first.commands, metadata.commands));

    snapshot.nodes[1].presentation.translate_x = 7;
    ++snapshot.nodes[1].revision;
    auto moved_tree = runtime::RenderTreeBuilder::Build(snapshot, &metadata_tree);
    auto moved = runtime::DisplayListBuilder::Build(moved_tree, window, font, 3);
    assert(GlyphContent(moved.commands) == glyphs);
    assert(std::get<contracts::DrawGlyphRun>(GlyphContent(moved.commands)->commands.front())
               .glyphs.data() == glyph_data);
    assert(!contracts::SamePaintCommands(first.commands, moved.commands));
    Equivalent(moved, runtime::ReferenceDisplayListBuilder::Build(moved_tree, window, font, 3));

    snapshot.nodes[2].style.foreground = {230, 70, 90, 255};
    ++snapshot.nodes[2].revision;
    auto changed_tree = runtime::RenderTreeBuilder::Build(snapshot, &moved_tree);
    auto changed = runtime::DisplayListBuilder::Build(changed_tree, window, font, 4);
    const auto changed_glyphs = GlyphContent(changed.commands);
    assert(changed_glyphs->id == glyphs->id && changed_glyphs->revision > glyphs->revision);
    assert(changed_glyphs != glyphs);
    assert(std::get<contracts::DrawGlyphRun>(glyphs->commands.front()).color.r == 250);
    assert(std::get<contracts::DrawGlyphRun>(changed_glyphs->commands.front()).color.r == 230);
    assert(std::get<contracts::PaintInstance>(changed.commands.front()).content->revision >
           first_root->revision);

    snapshot.nodes[1].children.clear();
    const auto removed_source = snapshot.nodes.back();
    snapshot.nodes.pop_back();
    auto removed_tree = runtime::RenderTreeBuilder::Build(snapshot, &changed_tree);
    const auto removed = runtime::DisplayListBuilder::Build(removed_tree, window, font, 5);
    assert(!GlyphContent(removed.commands));
    assert(std::get<contracts::DrawGlyphRun>(glyphs->commands.front()).color.r == 250);

    snapshot.nodes[1].children = {{2, 2}};
    snapshot.nodes.push_back(removed_source);
    snapshot.nodes[2].id = {2, 2};
    auto replaced_tree = runtime::RenderTreeBuilder::Build(snapshot, &removed_tree);
    const auto replaced = runtime::DisplayListBuilder::Build(replaced_tree, window, font, 6);
    assert(GlyphContent(replaced.commands)->id != glyphs->id);
    Equivalent(replaced,
               runtime::ReferenceDisplayListBuilder::Build(replaced_tree, window, font, 6));
}

void DeepScene()
{
    runtime::RenderTree tree;
    tree.root = {0, 1};
    for (std::uint32_t i = 0; i < 200; ++i) {
        auto node = test_support::PaintNode(i, {0, 0, 100, 70});
        if (i + 1 < 200) {
            node.children = {{i + 1, 1}};
        } else {
            node.visuals = prism::runtime::VisualContent({runtime::RectVisual{{40, 80, 120, 255}}});
        }
        tree.nodes.push_back(std::move(node));
    }
    Equivalent(runtime::DisplayListBuilder::Build(tree, window, font, 1),
               runtime::ReferenceDisplayListBuilder::Build(tree, window, font, 1));
}

void InvalidOptionalPaint()
{
    auto tree = test_support::PaintSceneFixture();
    const contracts::NodeId task{3, 1};
    tree.nodes[3].contour.reset();
    tree.nodes[3].visuals =
        prism::runtime::VisualContent({runtime::RoundedRectVisual{-1, {255, 255, 255, 255}}});
    assert(!runtime::DisplayListBuilder::BuildSubtree(tree, task, window, font, 1));
    assert(!runtime::DisplayListBuilder::BuildWithSubtreeOpacity(tree, task, .5, window, font, 1));
}

runtime::ShapedText Shape(std::string_view, double)
{
    return {{{36, {0, 18}}}, 14, 22};
}

void RegionMountPreservesContent()
{
    using namespace runtime;
    Blueprint root;
    root.kind = Kind::Column;
    Blueprint text;
    text.kind = Kind::Text;
    text.properties = {{DslProperty::Text, std::string("A")},
                       {DslProperty::Width, 100.0},
                       {DslProperty::Height, 26.0}};
    Blueprint slot;
    slot.region = "content";
    slot.properties = {{DslProperty::Width, 100.0}, {DslProperty::Height, 40.0}};
    root.children = {text, slot};
    Scene scene(root, Shape, font);
    scene.SetViewport({120, 80});
    const auto first = scene.Build(window);
    assert(first);
    const auto glyphs = GlyphContent(first->commands);
    assert(glyphs);

    Blueprint content;
    content.properties = {{DslProperty::Width, 30.0},
                          {DslProperty::Height, 20.0},
                          {DslProperty::Background, contracts::Color{40, 80, 120, 255}}};
    const RegionUpdate update{"content", content};
    assert(prism::tests::MountRegionsForTest(scene, std::span(&update, 1), {}));
    const auto mounted = scene.Build(window);
    assert(mounted && GlyphContent(mounted->commands) == glyphs);
}

void PainterOrder()
{
    auto tree = test_support::PaintSceneFixture();
    auto list = runtime::DisplayListBuilder::Build(tree, window, font, 1);
    Equivalent(list, runtime::ReferenceDisplayListBuilder::Build(tree, window, font, 1));
    const auto glyphs = GlyphContent(list.commands);
    std::swap(tree.nodes[1].children[1], tree.nodes[1].children[2]);
    auto reordered = runtime::DisplayListBuilder::Build(tree, window, font, 2);
    assert(GlyphContent(reordered.commands) == glyphs);
    assert(!contracts::SamePaintCommands(list.commands, reordered.commands));
    Equivalent(reordered, runtime::ReferenceDisplayListBuilder::Build(tree, window, font, 2));

    const contracts::NodeId task{3, 1};
    runtime::VisualPresentation owner;
    runtime::VisualPresentation panel;
    owner.opacity = .91;
    owner.scale_x = .97;
    owner.scale_y = .96;
    panel.opacity = .65;
    panel.scale_x = .85;
    panel.scale_y = .84;
    panel.rotate_x_degrees = -11;
    const auto presented = test_support::PresentedSubtreeTree(tree, task, panel, owner);
    const auto frame = runtime::DisplayListBuilder::Build(presented, window, font, 3);
    const auto reference = runtime::ReferenceDisplayListBuilder::Build(presented, window, font, 3);
    Equivalent(frame, reference);
    assert(GlyphContent(frame.commands) == glyphs);
    for (double opacity : {0.0, .4, 1.0}) {
        auto graph = runtime::DisplayListBuilder::BuildWithSubtreeOpacity(tree, task, opacity,
                                                                          window, font, 4);
        auto raw = runtime::ReferenceDisplayListBuilder::BuildWithSubtreeOpacity(
            tree, task, opacity, window, font, 4);
        assert(graph && raw);
        Equivalent(*graph, *raw);
    }

    auto exported = runtime::DisplayListBuilder::CaptureSubtree(tree, task, font);
    auto raw_exported = runtime::ReferenceDisplayListBuilder::CaptureSubtree(tree, task, font);
    assert(exported && raw_exported);
    tree.nodes[3].visible = false;
    auto body = runtime::DisplayListBuilder::Build(tree, window, font, 5);
    auto raw_body = runtime::ReferenceDisplayListBuilder::Build(tree, window, font, 5);
    Equivalent(test_support::ComposeSubtreePaint(body, *exported, panel),
               test_support::ComposeSubtreePaint(raw_body, *raw_exported, panel));
    assert(!runtime::DisplayListBuilder::BuildSubtree(tree, {1, 1}, window, font, 6));
}
} // namespace

int main()
{
    BudgetedPainter();
    Identities();
    DeepScene();
    InvalidOptionalPaint();
    RegionMountPreservesContent();
    PainterOrder();
    std::cout << "Paint Scene identities, immutable glyph references and independent painter "
                 "reference passed\n";
}
