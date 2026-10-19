#include "../prism/runtime/scene_node_layout_p.hpp"
#include "../prism/runtime/scene_node_properties_p.hpp"
#include "prism/runtime/region_transaction.hpp"
#include "prism/runtime/scene_construction.hpp"
#include "prism/runtime/text_buffer.hpp"
#include "support/paint_commands.hpp"
#include "support/region_transactions.hpp"
#include <cassert>
#include <chrono>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <variant>

using namespace prism;
using namespace prism::runtime;

namespace {
ShapedText Shape(std::string_view text, double size)
{
    ShapedText result;
    result.width = text.size() * 7;
    result.height = size;
    return result;
}

ShapedText RejectShape(std::string_view text, double size)
{
    if (text == "reject") {
        throw std::runtime_error("Rejected candidate shaping");
    }
    return Shape(text, size);
}

ShapedText StructuralShape(std::string_view text, double size)
{
    auto result = Shape(text, size);
    result.glyphs.resize(text.size() > 100000 ? text.size() : 1);
    if (text == "invalid-glyph") {
        result.glyphs.front().glyph_index = UINT16_MAX + 1U;
    } else if (text == "invalid-origin") {
        result.glyphs.front().origin.x = std::numeric_limits<double>::quiet_NaN();
    } else if (text == "invalid-metric") {
        result.width = std::numeric_limits<double>::quiet_NaN();
    }
    return result;
}

contracts::ThemeSnapshot Theme(std::uint64_t generation = 1)
{
    contracts::ThemeSnapshot value;
    value.id = "fixture";
    value.name = "Fixture";
    value.generation = generation;
    value.colors = {{"surface", {20, 30, 40, 255}}};
    return value;
}

Blueprint Box(double width, double height)
{
    Blueprint value;
    value.properties = {{DslProperty::Width, width}, {DslProperty::Height, height}};
    return value;
}

Blueprint Action(std::string name)
{
    auto value = Box(50, 30);
    value.properties.push_back({DslProperty::Action, std::move(name)});
    value.properties.push_back({DslProperty::Background, contracts::Color{70, 80, 90, 255}});
    return value;
}

Blueprint Slot(std::string name, std::string placeholder)
{
    auto value = Box(100, 60);
    value.region = std::move(name);
    value.children.push_back(Action(std::move(placeholder)));
    return value;
}

Blueprint Layout()
{
    Blueprint value;
    value.kind = Kind::Column;
    auto retained = Action("retained");
    retained.bindings = {{"retained_color", DslProperty::Background}};
    value.children = {std::move(retained), Slot("first", "old-first"),
                      Slot("second", "old-second")};
    return value;
}

std::unique_ptr<Scene> Construct(Blueprint blueprint,
                                 std::optional<contracts::ThemeSnapshot> theme = {})
{
    SceneConstruction builder(std::move(blueprint), Shape, {}, std::move(theme));
    const auto deadline = std::chrono::steady_clock::time_point::max();
    while (!builder.Advance(2, deadline)) {
    }
    return builder.TakeScene();
}

contracts::DisplayList Build(Scene &scene)
{
    auto list = scene.Build({1});
    assert(list);
    scene.AcknowledgeComposite();
    return *list;
}

bool HasColor(const contracts::DisplayList &list, contracts::Color color)
{
    for (const auto &command : prism::tests::ExpandedPaintCommands(list.commands)) {
        if (const auto *fill = std::get_if<contracts::FillRect>(&command)) {
            if (fill->color == color) {
                return true;
            }
        }
    }
    return false;
}

contracts::NodeId ActionId(Scene &scene, std::string_view action)
{
    const auto input = scene.CaptureInputSnapshot();
    for (const auto &node : input->nodes) {
        if (node.visible && node.action == action) {
            return node.id;
        }
    }
    assert(false && "Expected visible action");
    return {};
}

void CheckConstruction()
{
    auto source = Layout();
    SceneConstruction builder(source, Shape);
    assert(!builder.Ready() && builder.ConstructedNodes() == 0);
    assert(!builder.Advance(128, std::chrono::steady_clock::time_point::min()));
    assert(builder.ConstructedNodes() == 0);
    assert(!builder.Advance(1, std::chrono::steady_clock::time_point::max()));
    assert(builder.ConstructedNodes() == 1);
    while (!builder.Advance(2, std::chrono::steady_clock::time_point::max())) {
    }
    assert(builder.ConstructedNodes() == 6);
    auto built = builder.TakeScene();
    Scene direct(source, Shape);
    assert(built->SetViewport({300, 200}) && direct.SetViewport({300, 200}));
    assert(contracts::SamePaintCommands(Build(*built).commands, Build(direct).commands));
    bool consumed = false;
    try {
        (void)builder.TakeScene();
    } catch (const std::logic_error &) {
        consumed = true;
    }
    assert(consumed);
}

void CheckStableMount()
{
    auto scene = Construct(Layout());
    assert(scene->SetViewport({300, 200}));
    Build(*scene);
    const auto root = scene->RootId();
    const auto first = scene->RegionId("first");
    const auto second = scene->RegionId("second");
    const contracts::NodeId retained{1, 1};
    const contracts::NodeId removed{3, 1};
    assert(scene->FocusNext() && scene->FocusedAction() == "retained");
    assert(scene->SetPointer({10, 10}));
    const auto revision = scene->TransactionRevision();
    auto content = Action("new-first");
    content.bindings.push_back({"new_width", DslProperty::Width});
    const RegionUpdate update{"first", content};
    auto candidate = prism::tests::PrepareReadyForTest(*scene, std::span(&update, 1), {});
    assert(scene->TransactionRevision() == revision); // focus/pointer do not stale a candidate
    const contracts::Color green{10, 180, 30, 255};
    assert(prism::tests::CommitRegionsForTest(
        *scene, *candidate,
        {{"retained_color", green}, {"new_width", 23.0}, {"not_mounted_yet", true}}));
    assert(scene->RootId() == root && scene->RegionId("first") == first);
    assert(scene->RegionId("second") == second && scene->RegionMounted("first"));
    assert(!scene->RegionMounted("second"));
    assert(scene->FocusedAction() == "retained");
    assert(!scene->SetPointer({10, 10}));
    assert(!scene->IsVisible(removed) && scene->Bounds(removed) == contracts::LogicalRect{});
    assert(scene->IsVisible(retained));
    assert(candidate->Consumed());
    assert(!prism::tests::CommitRegionsForTest(*scene, *candidate, {}));
    auto list = Build(*scene);
    assert(HasColor(list, green));
    const auto first_action = ActionId(*scene, "new-first");
    assert(first_action != removed);
    assert(scene->Bounds(first_action).width == 23);
    assert(scene->ActionAt({10, 40}) == "new-first");
    assert(scene->SetBinding("new_width", 35.0));
    Build(*scene);
    assert(scene->Bounds(first_action).width == 35);

    // A second mount has a distinct identity and keeps the first region intact.
    const RegionUpdate other{"second", Action("new-second")};
    assert(prism::tests::MountRegionsForTest(*scene, std::span(&other, 1), {}));
    Build(*scene);
    const auto second_action = ActionId(*scene, "new-second");
    assert(second_action != first_action && second_action != (contracts::NodeId{5, 1}));
    assert(scene->Bounds(first_action).width == 35 && scene->IsVisible(second_action));
    assert(!scene->IsVisible({5, 1}));
    assert(scene->FocusNext() && scene->FocusedAction() == "new-first");
    assert(scene->FocusNext() && scene->FocusedAction() == "new-second");
    auto changed = Theme(2);
    assert(scene->ApplyTheme(changed)); // theme rebuild works with sparse IDs/bindings
    assert(scene->SetBinding("new_width", 39.0));
    Build(*scene);
    assert(scene->Bounds(first_action).width == 39 && scene->RegionMounted("first"));
}

void CheckLayoutCacheIsolation()
{
    NodeLayoutState live;
    live.bounds = {10, 20, 100, 40};
    live.scroll_offset = 12;
    live.scroll_content_height = 200;
    ShapedText shape;
    shape.width = 30;
    shape.height = 15;
    shape.glyphs.push_back({17, {2, 3}});
    live.SetShape(shape);
    auto candidate = live;
    assert(&candidate.Shape() == &live.Shape());
    candidate.bounds.y += 40;
    candidate.scroll_offset = 32;
    candidate.scroll_content_height = 250;
    assert(live.scroll_offset == 12 && live.scroll_content_height == 200);
    assert(live.bounds.y == 20);
    shape.glyphs.front().glyph_index = 29;
    candidate.SetShape(shape);
    assert(live.Shape().glyphs.front().glyph_index == 17);
    assert(candidate.Shape().glyphs.front().glyph_index == 29);
    live.Swap(candidate);
    assert(live.scroll_offset == 32 && live.scroll_content_height == 250);
    assert(candidate.scroll_offset == 12 && candidate.scroll_content_height == 200);
    assert(live.bounds.y == 60 && live.Shape().glyphs.front().glyph_index == 29);
    assert(candidate.bounds.y == 20 && candidate.Shape().glyphs.front().glyph_index == 17);
    candidate.SetShape({});
    assert(candidate.Shape().glyphs.empty() && candidate.Shape().width == 0);
    assert(live.Shape().width == 30);
}

void CheckEditorProjection()
{
    TextBuffer live;
    assert(live.Assign("abc"));
    live.Select(3);
    assert(live.Insert("d"));
    live.Select(1);
    live.Select(3, true);
    live.scroll_x = 4;
    live.scroll_y = 9;
    live.reveal = false;
    auto projected = live.ProjectVisualState();
    assert(projected.Text() == "abcd" && projected.Selection() == "bc");
    assert(projected.Cursor() == 3 && projected.Anchor() == 1);
    assert(projected.scroll_x == 4 && projected.scroll_y == 9 && !projected.reveal);
    assert(!projected.Key(0x1d, true, false, false)); // no live undo history
    assert(projected.Insert("X"));
    assert(live.Text() == "abcd" && live.Selection() == "bc");
    assert(live.Key(0x1d, true, false, false));
    assert(live.Text() == "abc");
    auto redo_projection = live.ProjectVisualState();
    assert(!redo_projection.Key(0x1c, true, false, false));
    assert(live.Key(0x1c, true, false, false) && live.Text() == "abcd");
}

InteractionResult EditorKey(Scene &scene, unsigned key, bool control = false)
{
    return scene.HandleInput(contracts::KeyEvent{
        {1}, key, contracts::ButtonState::Pressed, false, 0, {}, {false, control}});
}

void CheckRetainedEditorPublication()
{
    auto layout = Layout();
    auto editor = Action("edit");
    editor.kind = Kind::TextField;
    editor.properties.push_back({DslProperty::Text, std::string("abc")});
    editor.bindings.push_back({"document", DslProperty::Text});
    layout.children.front() = std::move(editor);
    Scene scene(std::move(layout), Shape);
    scene.SetViewport({300, 200});
    Build(scene);
    scene.FocusNext();
    assert(scene.FocusedAction() == "edit");
    auto edited = scene.HandleInput(contracts::TextInputEvent{{1}, "X"});
    assert(edited.text_edit && edited.text_edit->text == "Xabc");
    const RegionUpdate update{"first", Action("new")};
    auto prepared = prism::tests::PrepareReadyForTest(scene, std::span(&update, 1), {});
    EditorKey(scene, 0x4d); // live cursor changes after candidate projection
    assert(prism::tests::CommitRegionsForTest(scene, *prepared, {}));
    edited = scene.HandleInput(contracts::TextInputEvent{{1}, "Y"});
    assert(edited.text_edit && edited.text_edit->text == "XabcY");
    edited = EditorKey(scene, 0x1d, true);
    assert(edited.text_edit && edited.text_edit->text == "Xabc");
    edited = EditorKey(scene, 0x1d, true);
    assert(edited.text_edit && edited.text_edit->text == "abc");

    auto replacement = prism::tests::PrepareReadyForTest(scene, std::span(&update, 1), {}, true);
    assert(prism::tests::CommitRegionsForTest(scene, *replacement,
                                              {{"document", std::string("model")}}));
    edited = scene.HandleInput(contracts::TextInputEvent{{1}, "Z"});
    assert(edited.text_edit && edited.text_edit->text == "Zmodel");
    edited = EditorKey(scene, 0x1d, true);
    assert(edited.text_edit && edited.text_edit->text == "model");
    assert(!EditorKey(scene, 0x1d, true).text_edit); // replaced text retired old history
}

void CheckAuthoredStateIsolation()
{
    NodeProperties live;
    live.SetResolved(DslProperty::Width, 40.0);
    live.MarkExplicit(DslProperty::Width);
    live.AddThemeRef({"surface", DslProperty::Background});
    auto first = live;
    auto second = live;
    assert(&first.Values() == &live.Values());
    assert(&second.Explicit() == &live.Explicit());
    first.SetAuthored(DslProperty::Background, contracts::Color{1, 2, 3, 255});
    assert(first.ThemeRefs().empty());
    assert(live.ThemeRefs().size() == 1 && second.ThemeRefs().size() == 1);
    assert(!live.Values().contains(DslProperty::Background));
    assert(!second.Explicit().contains(DslProperty::Background));
    live.SetResolved(DslProperty::Width, 80.0);
    assert(std::get<double>(second.Values().at(DslProperty::Width)) == 40.0);
    assert(std::get<double>(first.Values().at(DslProperty::Width)) == 40.0);
    live = first;
    assert(live.ThemeRefs().empty() && &live.Values() == &first.Values());
    first.SetResolved(DslProperty::Width, 80.0);
    assert(std::get<double>(live.Values().at(DslProperty::Width)) == 40.0);
    second.MarkExplicit(DslProperty::Height);
    assert(!live.Explicit().contains(DslProperty::Height));
}

// Retained nodes have different addresses in a candidate. Published indices must
// resolve them in the live scene, and must stop resolving a removed generation
// when its slot is reused by another region subtree.
void CheckPublishedIdentityIndices()
{
    auto layout = Layout();
    layout.children.front().bindings.push_back({"shared_width", DslProperty::Width});
    Scene scene(std::move(layout), Shape);
    scene.SetViewport({300, 200});
    const contracts::NodeId retained{1, 1};
    contracts::NodeId previous;
    for (int iteration = 0; iteration < 4; ++iteration) {
        auto content = Slot("nested", "nested-action");
        content.bindings.push_back({"shared_width", DslProperty::Width});
        content.bindings.push_back(
            {iteration % 2 ? "odd_width" : "even_width", DslProperty::Width});
        const RegionUpdate update{"first", std::move(content)};
        auto prepared = prism::tests::PrepareReadyForTest(scene, std::span(&update, 1), {}, true);
        const auto nested = prepared->RegionId("nested");
        assert(nested);
        if (previous) {
            assert(nested.index == previous.index && nested != previous);
        }
        // A rejected projection must leave both index sets usable for retry.
        assert(!prism::tests::CommitRegionsForTest(scene, *prepared,
                                                   {{"shared_width", std::string("invalid")}}));
        assert(prepared->RegionId("nested") == nested);
        assert(scene.RegionId("nested") == previous);
        assert(prism::tests::CommitRegionsForTest(scene, *prepared, {}));
        prepared.reset();

        assert(scene.RegionId("nested") == nested);
        assert(scene.IsNodeInRegion(nested, "first"));
        assert(scene.SetBinding("shared_width", 61.0 + iteration));
        assert(scene.AcceptsBinding(iteration % 2 ? "odd_width" : "even_width", 70.0));
        assert(!scene.AcceptsBinding(iteration % 2 ? "even_width" : "odd_width", 70.0));
        Build(scene);
        assert(scene.Bounds(retained).width == 61.0 + iteration);
        assert(scene.Bounds(nested).width == 61.0 + iteration);
        if (previous) {
            assert(!scene.IsNodeInRegion(previous, "first"));
            assert(!scene.SetProperty(previous, DslProperty::Width, 99.0));
        }
        previous = nested;
    }
    const RegionUpdate remove{"first", Action("plain")};
    assert(prism::tests::ReplaceRegionsForTest(scene, std::span(&remove, 1), {}));
    assert(!scene.RegionId("nested"));
    assert(!scene.AcceptsBinding("odd_width", 70.0));
    assert(scene.SetBinding("shared_width", 80.0));
    Build(scene);
    assert(scene.Bounds(retained).width == 80.0);
}

void CheckRollback()
{
    Scene scene(Layout(), Shape);
    assert(scene.SetViewport({300, 200}));
    const auto original = Build(scene);
    assert(scene.FocusNext());
    assert(scene.FocusNext() && scene.FocusedAction() == "old-first");
    Build(scene);
    const auto stats = scene.GetRenderStats();
    const auto revision = scene.TransactionRevision();
    const auto pixels = scene.PixelsRevision();
    const auto bounds = scene.Bounds({3, 1});
    std::string diagnostic;
    const RegionUpdate good{"first", Action("new")};
    auto candidate = prism::tests::PrepareReadyForTest(scene, std::span(&good, 1), {});
    assert(!prism::tests::CommitRegionsForTest(
        scene, *candidate, {{"retained_color", std::string("bad")}}, &diagnostic));
    assert(!diagnostic.empty());
    assert(scene.GetRenderStats() == stats && scene.TransactionRevision() == revision);
    assert(scene.PixelsRevision() == pixels && scene.Bounds({3, 1}) == bounds);
    assert(scene.FocusedAction() == "old-first" && !scene.RegionMounted("first"));
    const RegionUpdate unknown{"missing", Action("new")};
    assert(!prism::tests::MountRegionsForTest(scene, std::span(&unknown, 1), {}, &diagnostic));
    const RegionUpdate duplicate[] = {good, good};
    assert(!prism::tests::MountRegionsForTest(scene, duplicate, {}, &diagnostic));
    assert(scene.GetRenderStats() == stats && scene.TransactionRevision() == revision);
    assert(prism::tests::CommitRegionsForTest(scene, *candidate, {}));
    assert(!scene.FocusedAction()); // only removed placeholder focus is cleared
    Build(scene);
    assert(!prism::tests::MountRegionsForTest(scene, std::span(&good, 1), {}, &diagnostic));
    assert(scene.RegionMounted("first"));
    (void)original;
}

void CheckLatestStateAndTheme()
{
    auto theme = Theme();
    Scene scene(Layout(), Shape, {}, theme);
    assert(scene.SetViewport({300, 200}));
    Build(scene);
    auto colored = Action("colored");
    colored.theme_refs.push_back({"surface", DslProperty::Background});
    const RegionUpdate update{"first", colored};
    auto candidate = prism::tests::PrepareReadyForTest(scene, std::span(&update, 1), {});
    const auto revision = scene.TransactionRevision();
    assert(scene.SetProperty({1, 1}, DslProperty::Width, 75.0));
    assert(!prism::tests::CommitRegionsForTest(scene, *candidate, {}));
    theme.generation = 2;
    theme.colors.front().value = {150, 20, 100, 255};
    assert(scene.ApplyTheme(theme));
    candidate = prism::tests::PrepareReadyForTest(scene, std::span(&update, 1), {});
    assert(prism::tests::CommitRegionsForTest(scene, *candidate, {}));
    auto list = Build(scene);
    assert(HasColor(list, theme.colors.front().value));
    assert(scene.Bounds({1, 1}).width == 75); // unbound property survives mount and theme

    const auto stats = scene.GetRenderStats();
    const auto before = scene.PixelsRevision();
    assert(!prism::tests::ApplyBindingsForTest(scene, {{"retained_color", 3.0}}));
    assert(scene.GetRenderStats() == stats && scene.PixelsRevision() == before);
    const contracts::Color projected{1, 2, 3, 255};
    assert(prism::tests::ApplyBindingsForTest(
        scene, {{"retained_color", projected}, {"future_key", false}}));
    assert(HasColor(Build(scene), projected));
}

void CheckBatchOrderAndDetached()
{
    Scene scene(Layout(), Shape);
    assert(scene.SetViewport({300, 200}));
    Build(scene);
    auto first = Action("first-action");
    auto second = Action("second-action");
    const contracts::Color red{210, 10, 10, 255};
    const contracts::Color blue{10, 10, 210, 255};
    first.properties.push_back({DslProperty::Background, red});
    second.properties.push_back({DslProperty::Background, blue});
    // Completion order is intentionally the reverse of authored slot order.
    const RegionUpdate updates[] = {{"second", second}, {"first", first}};
    auto candidate = prism::tests::PrepareReadyForTest(scene, updates, {});
    assert(prism::tests::PrepareLayoutForTest(*candidate, scene, {}));
    assert(prism::tests::CommitRegionsForTest(scene, *candidate, {}));
    const auto list = Build(scene);
    std::vector<contracts::Color> colors;
    for (const auto &command : prism::tests::ExpandedPaintCommands(list.commands)) {
        if (const auto *fill = std::get_if<contracts::FillRect>(&command)) {
            if (fill->color == red || fill->color == blue) {
                colors.push_back(fill->color);
            }
        }
    }
    assert((colors == std::vector<contracts::Color>{red, blue}));
    assert(scene.RegionMounted("first") && scene.RegionMounted("second"));

    Scene rollback(Layout(), Shape);
    assert(rollback.SetViewport({300, 200}));
    Build(rollback);
    const auto revision = rollback.TransactionRevision();
    auto invalid = second;
    invalid.theme_refs.push_back({"missing", DslProperty::Background});
    const RegionUpdate bad[] = {{"first", first}, {"second", invalid}};
    assert(!prism::tests::MountRegionsForTest(rollback, bad, {}));
    assert(!rollback.RegionMounted("first") && !rollback.RegionMounted("second"));
    assert(rollback.TransactionRevision() == revision);
}

void CheckShapingFailure()
{
    Scene scene(Layout(), RejectShape);
    assert(scene.SetViewport({300, 200}));
    Build(scene);
    const auto revision = scene.TransactionRevision();
    const auto stats = scene.GetRenderStats();
    Blueprint text;
    text.kind = Kind::Text;
    text.properties.push_back({DslProperty::Text, std::string("reject")});
    const RegionUpdate update{"first", std::move(text)};
    std::string diagnostic;
    assert(!prism::tests::MountRegionsForTest(scene, std::span(&update, 1), {}, &diagnostic));
    assert(diagnostic == "Rejected candidate shaping");
    assert(scene.TransactionRevision() == revision && scene.GetRenderStats() == stats);
    assert(!scene.RegionMounted("first") && scene.ActionAt({10, 40}) == "old-first");
}

void CheckCandidateProvenance()
{
    auto theme = Theme();
    theme.colors.push_back({"alias", theme.colors.front().value});
    auto layout = Layout();
    layout.children.front().theme_refs.push_back({"surface", DslProperty::Background});
    Scene scene(layout, Shape, {}, theme);
    assert(scene.SetViewport({300, 200}));
    assert(scene.SetProperty({1, 1}, DslProperty::Width, 75.0));
    Build(scene);
    assert(scene.FocusNext() && scene.FocusedAction() == "retained");
    Build(scene);
    const auto revision = scene.TransactionRevision();
    const auto stats = scene.GetRenderStats();
    const auto pixels = scene.PixelsRevision();
    const RegionUpdate update{"first", Action("new")};
    std::string diagnostic;

    Scene foreign(layout, Shape, {}, theme);
    auto candidate = prism::tests::PrepareReadyForTest(foreign, std::span(&update, 1), {});
    assert(!prism::tests::CommitRegionsForTest(scene, *candidate, {}, &diagnostic));
    assert(!diagnostic.empty() && !candidate->Consumed());
    assert(scene.GetRenderStats() == stats && scene.PixelsRevision() == pixels);
    assert(scene.TransactionRevision() == revision && !scene.RegionMounted("first"));
    // Only binding projection is public; callers cannot replace retained descriptors.
    candidate = prism::tests::PrepareReadyForTest(scene, std::span(&update, 1), {});
    const contracts::Color projected{50, 180, 70, 255};
    assert(prism::tests::PrepareLayoutForTest(*candidate, scene, {{"retained_color", projected}}));
    assert(prism::tests::CommitRegionsForTest(scene, *candidate, {{"retained_color", projected}}));
    assert(scene.Bounds({1, 1}).width == 75 && scene.FocusedAction() == "retained");
    assert(HasColor(Build(scene), projected));
}

void CheckStructuralRollback()
{
    Scene scene(Layout(), StructuralShape, {7});
    assert(scene.SetViewport({300, 200}));
    Build(scene);
    const auto revision = scene.TransactionRevision();
    const auto stats = scene.GetRenderStats();
    const auto pixels = scene.PixelsRevision();
    const std::string cases[] = {std::string(100001, 'i'), "invalid-glyph", "invalid-origin",
                                 "invalid-metric"};
    for (const auto &text : cases) {
        Blueprint content;
        content.kind = Kind::Text;
        content.properties.push_back({DslProperty::Text, text});
        const RegionUpdate update{"first", std::move(content)};
        std::string diagnostic;
        assert(!prism::tests::MountRegionsForTest(scene, std::span(&update, 1), {}, &diagnostic));
        assert(!diagnostic.empty());
        assert(scene.TransactionRevision() == revision && scene.GetRenderStats() == stats);
        assert(scene.PixelsRevision() == pixels && !scene.RegionMounted("first"));
        assert(scene.ActionAt({10, 40}) == "old-first");
    }
    // The backend's exact glyph count boundary is still accepted.
    Blueprint boundary;
    boundary.kind = Kind::Text;
    boundary.properties.push_back({DslProperty::Text, std::string(100000, 'i')});
    const RegionUpdate valid{"first", std::move(boundary)};
    assert(prism::tests::MountRegionsForTest(scene, std::span(&valid, 1), {}));
    assert(scene.RegionMounted("first"));
}

void CheckLayoutPreparationDoesNotAuthorizeCommit()
{
    Scene scene(Layout(), StructuralShape);
    assert(scene.SetViewport({300, 200}));
    Build(scene);
    const auto revision = scene.TransactionRevision();
    Blueprint text;
    text.kind = Kind::Text;
    text.properties.push_back({DslProperty::Text, std::string("invalid-glyph")});
    const RegionUpdate update{"first", text};
    auto candidate = prism::tests::PrepareReadyForTest(scene, std::span(&update, 1), {});

    assert(prism::tests::PrepareLayoutForTest(*candidate, scene, {}));
    assert(Has(candidate->PendingDirty(), Dirty::Paint));
    assert(!prism::tests::CommitRegionsForTest(scene, *candidate, {}));
    assert(scene.TransactionRevision() == revision && !scene.RegionMounted("first"));
    assert(scene.ActionAt({10, 40}) == "old-first");
}

std::size_t shape_calls{};

ShapedText CountShape(std::string_view text, double size)
{
    ++shape_calls;
    return Shape(text, size);
}

void CheckPreparedLayoutReuse()
{
    auto layout = Layout();
    Blueprint text;
    text.kind = Kind::Text;
    text.properties.push_back({DslProperty::Text, std::string("retained text")});
    text.bindings.push_back({"text", DslProperty::Text});
    layout.children.push_back(text);
    Scene scene(layout, CountShape);
    assert(scene.SetViewport({300, 200}));
    Build(scene);
    const RegionUpdate update{"first", Action("new")};
    auto candidate = prism::tests::PrepareReadyForTest(scene, std::span(&update, 1), {});
    assert(prism::tests::PrepareLayoutForTest(*candidate, scene, {}));
    const auto prepared_calls = shape_calls;
    assert(prism::tests::CommitRegionsForTest(scene, *candidate, {}));
    // Command validation must not shape an unchanged, already measured tree.
    assert(shape_calls == prepared_calls);
    Build(scene);

    candidate = prism::tests::PrepareReadyForTest(scene, std::span(&update, 1), {}, true);
    assert(prism::tests::PrepareLayoutForTest(*candidate, scene, {}));
    const auto before_changed_binding = shape_calls;
    assert(
        prism::tests::CommitRegionsForTest(scene, *candidate, {{"text", std::string("changed")}}));
    assert(shape_calls > before_changed_binding);
}

void CheckPreparedImageRefresh()
{
    auto layout = Layout();
    Blueprint image;
    image.kind = Kind::Image;
    image.properties.push_back({DslProperty::Source, contracts::ResourceId{9}});
    layout.children.push_back(image);
    Scene scene(layout, Shape);
    assert(scene.SetViewport({300, 300}));
    assert(scene.ImageReady({9}, {20, 30}));
    Build(scene);
    const RegionUpdate update{"first", Action("new")};
    auto candidate = prism::tests::PrepareReadyForTest(scene, std::span(&update, 1), {});
    assert(prism::tests::PrepareLayoutForTest(*candidate, scene, {}));
    const auto revision = scene.TransactionRevision();
    assert(scene.ImageReady({9}, {40, 50}));
    assert(scene.TransactionRevision() == revision);
    assert(prism::tests::CommitRegionsForTest(scene, *candidate, {}));
    // Inspect committed geometry before the next live Build can repair it.
    assert(scene.Bounds({6, 1}).width == 40);
    assert(scene.Bounds({6, 1}).height == 50);
}

void CheckBudgetedProjection()
{
    Scene scene(Layout(), Shape);
    scene.SetViewport({300, 200});
    Build(scene);
    const auto revision = scene.TransactionRevision();
    auto content = Box(100, 60);
    for (int i = 0; i < 64; ++i) {
        auto child = Action("budget-" + std::to_string(i));
        child.bindings.push_back({"width", DslProperty::Width});
        content.children.push_back(std::move(child));
    }
    const RegionUpdate update{"first", std::move(content)};
    auto candidate = prism::tests::PrepareReadyForTest(scene, std::span(&update, 1), {});
    BindingValues values{{"width", 41.0}};
    const auto before = candidate->CompletedWork();
    candidate->BeginLayout(scene, values);
    values.at("width") = 63.0;
    assert(candidate->LayoutPending() && candidate->CompletedWork() == before);
    assert(!candidate->AdvanceLayout(scene, 0, std::chrono::steady_clock::time_point::max()));
    assert(!candidate->AdvanceLayout(scene, 1, std::chrono::steady_clock::time_point::min()));
    assert(candidate->CompletedWork() == before);
    std::size_t turns{};
    while (!candidate->LayoutReady()) {
        const auto previous = candidate->CompletedWork();
        candidate->AdvanceLayout(scene, 1, std::chrono::steady_clock::time_point::max());
        assert(candidate->CompletedWork() - previous <= 1);
        assert(scene.TransactionRevision() == revision);
        assert(++turns < 65536);
    }
    assert(turns > 64);
    assert(prism::tests::CommitRegionsForTest(scene, *candidate, {{"width", 41.0}}));
    Build(scene);
    assert(scene.Bounds(ActionId(scene, "budget-63")).width == 41);

    candidate = prism::tests::PrepareReadyForTest(scene, std::span(&update, 1), {}, true);
    candidate->BeginLayout(scene, {{"width", -1.0}});
    bool failed{};
    try {
        while (!candidate->AdvanceLayout(scene, 1, std::chrono::steady_clock::time_point::max())) {
        }
    } catch (const std::invalid_argument &) {
        failed = true;
    }
    assert(failed && candidate->State() == RegionPreparationState::Failed);
    assert(scene.Bounds(ActionId(scene, "budget-63")).width == 41);
}

void CheckFrozenRegionBindings()
{
    Scene scene(Layout(), Shape);
    assert(scene.SetViewport({300, 200}));
    Build(scene);
    RegionUpdate update{"first", Action("new")};
    update.content.bindings.push_back({"width", DslProperty::Width});
    auto prepared = scene.PrepareRegions(std::span(&update, 1), {});
    update.content.bindings.front().name = "caller-changed";
    update.content.properties.clear();
    prism::tests::FinishRegionPreparation(scene, *prepared);
    assert(prism::tests::PrepareLayoutForTest(*prepared, scene, {{"width", 41.0}}));
    // Candidate projection remains private until commit, even with shared metadata.
    assert(scene.ActionAt({10, 40}) == "old-first");
    assert(prism::tests::CommitRegionsForTest(scene, *prepared, {{"width", 41.0}}));
    Build(scene);
    assert(scene.Bounds(ActionId(scene, "new")).width == 41);
    assert(scene.SetBinding("width", 53.0));
    Build(scene);
    assert(scene.Bounds(ActionId(scene, "new")).width == 53);
    assert(!scene.SetBinding("caller-changed", 60.0));
}

void CheckPreparationBudgetAndLifetime()
{
    const RegionUpdate update{"first", Action("new")};
    auto owner = Construct(Layout());
    owner->SetViewport({300, 200});
    auto prepared = owner->PrepareRegions(std::span(&update, 1), {});
    assert(!prepared->Ready() && prepared->ConstructedNodes() == 0);
    assert(!owner->AdvanceRegions(*prepared, 1, std::chrono::steady_clock::time_point::max()));
    assert(prepared->ConstructedNodes() == 1 && !owner->RegionMounted("first"));
    owner.reset();
    Scene foreign(Layout(), Shape);
    bool rejected = false;
    try {
        foreign.AdvanceRegions(*prepared, 1, std::chrono::steady_clock::time_point::max());
    } catch (const std::logic_error &) {
        rejected = true;
    }
    assert(rejected);

    Scene scene(Layout(), Shape);
    scene.SetViewport({300, 200});
    prepared = scene.PrepareRegions(std::span(&update, 1), {});
    const auto deadline = std::chrono::steady_clock::now();
    assert(!scene.AdvanceRegions(*prepared, 1, deadline) && prepared->ConstructedNodes() == 0);
    while (!prepared->Ready()) {
        const auto before = prepared->ConstructedNodes();
        scene.AdvanceRegions(*prepared, 1, std::chrono::steady_clock::time_point::max());
        assert(prepared->ConstructedNodes() >= before &&
               prepared->ConstructedNodes() <= before + 1);
    }
    assert(prism::tests::CommitRegionsForTest(scene, *prepared, {}));
    assert(prepared->Consumed() && !prism::tests::CommitRegionsForTest(scene, *prepared, {}));
}

void CheckExplicitPreparationAndIdentities()
{
    Scene scene(Layout(), Shape);
    scene.SetViewport({300, 200});
    Build(scene);
    auto content = Box(40, 30);
    content.region = "new-region";
    content.children.push_back(Action("new"));
    const RegionUpdate update{"first", content};
    auto prepared = scene.PrepareRegions(std::span(&update, 1), {});
    assert(prepared->State() == RegionPreparationState::Preparing);
    assert(scene.IsCurrent(*prepared));
    assert(!prism::tests::PrepareLayoutForTest(*prepared, scene, {}));
    assert(!prism::tests::CommitRegionsForTest(scene, *prepared, {}));
    assert(prepared->ConstructedNodes() == 0);
    bool unreadable = false;
    try {
        (void)prepared->RegionId("first");
    } catch (const std::logic_error &) {
        unreadable = true;
    }
    assert(unreadable && prepared->ConstructedNodes() == 0);

    prism::tests::FinishRegionPreparation(scene, *prepared);
    const auto abandoned = prepared->RegionId("new-region");
    const auto first_identity = prepared->Identity();
    assert(prepared->RegionId("first") == scene.RegionId("first"));
    assert(prepared->RegionId("second") == scene.RegionId("second"));
    prepared.reset();
    auto winner = prism::tests::PrepareReadyForTest(scene, std::span(&update, 1), {});
    auto loser = prism::tests::PrepareReadyForTest(scene, std::span(&update, 1), {});
    const auto published = winner->RegionId("new-region");
    assert(published.index == abandoned.index && published.generation != abandoned.generation);
    assert(winner->Identity().node_generation > first_identity.node_generation);
    assert(loser->RegionId("new-region") != published);
    assert(prism::tests::PrepareLayoutForTest(*winner, scene, {}));
    const auto candidate_input = winner->CaptureInputSnapshot(scene);
    assert(prism::tests::CommitRegionsForTest(scene, *winner, {}));
    assert(scene.RegionId("new-region") == published);
    assert(winner->State() == RegionPreparationState::Consumed);
    assert(!scene.IsCurrent(*loser) && !prism::tests::CommitRegionsForTest(scene, *loser, {}));
    assert(!prism::tests::PrepareLayoutForTest(*loser, scene, {}));
    // Stable node IDs alone do not grant authority to a candidate input snapshot.
    assert(!scene.ApplyInputSnapshot(candidate_input));
    assert(!scene.IsInputSnapshotAdopted(*candidate_input));
}

struct OwnedShape {
    std::shared_ptr<int> lifetime;

    ShapedText operator()(std::string_view text, double size) const
    {
        assert(lifetime);
        return Shape(text, size);
    }
};

void CheckProjectionDoesNotRetainOwnerCallback()
{
    auto lifetime = std::make_shared<int>(1);
    const std::weak_ptr<int> observed = lifetime;
    auto owner = std::make_unique<Scene>(Layout(), OwnedShape{lifetime});
    lifetime.reset();
    owner->SetViewport({300, 200});
    const RegionUpdate update{"first", Action("new")};
    auto prepared = prism::tests::PrepareReadyForTest(*owner, std::span(&update, 1), {});
    assert(prism::tests::PrepareLayoutForTest(*prepared, *owner, {}));
    assert(prepared->CaptureInputSnapshot(*owner));
    const auto retained = prepared->RegionId("second");
    owner.reset();
    assert(observed.expired());
    assert(prepared->RegionId("second") == retained);
    Scene other(Layout(), Shape);
    assert(!prism::tests::PrepareLayoutForTest(*prepared, other, {}));
    assert(!prism::tests::CommitRegionsForTest(other, *prepared, {}));
}

void CheckBindingOnlyCandidate()
{
    auto blueprint = Box(300, 200);
    auto retained_box = Box(50, 30);
    retained_box.region = "retained";
    retained_box.bindings = {{"width", DslProperty::Width}};
    Blueprint label;
    label.kind = Kind::Text;
    label.bindings = {{"label", DslProperty::Text}};
    retained_box.children.push_back(std::move(label));
    auto unchanged_box = Box(40, 20);
    unchanged_box.region = "unchanged";
    blueprint.children = {std::move(retained_box), std::move(unchanged_box)};
    Scene scene(std::move(blueprint), RejectShape);
    scene.SetViewport({300, 200});
    assert(!scene.SetBinding("width", 50.0));
    assert(scene.SetBinding("label", std::string("before")));
    Build(scene);
    const auto root = scene.RootId();
    const auto retained = scene.RegionId("retained");
    const auto unchanged = scene.RegionId("unchanged");
    const auto revision = scene.TransactionRevision();
    const auto input = scene.CaptureInputSnapshot();
    const BindingValues values{{"width", 80.0}, {"label", std::string("after")}};
    auto prepared = scene.PrepareBindings(values);
    assert(!prepared->Ready() && !prepared->Consumed());
    const auto forever = std::chrono::steady_clock::time_point::max();
    while (!prepared->Ready()) {
        const auto before = prepared->CompletedWork();
        scene.AdvanceRegions(*prepared, 1, forever);
        assert(prepared->CompletedWork() == before + 1);
        assert(scene.TransactionRevision() == revision && scene.Bounds(retained).width == 50);
    }
    prepared->BeginLayout(scene, values);
    while (!prepared->AdvanceLayout(scene, 1, forever)) {
        assert(scene.TransactionRevision() == revision && scene.Bounds(retained).width == 50);
    }
    assert(prepared->RegionId("retained") == retained);
    prepared->BeginValidation(scene, values);
    while (!prepared->AdvanceValidation(scene, 1, forever)) {
        assert(scene.TransactionRevision() == revision && scene.Bounds(retained).width == 50);
    }
    assert(scene.CommitRegions(*prepared, values));
    assert(prepared->Consumed());
    assert(scene.RootId() == root && scene.RegionId("retained") == retained &&
           scene.RegionId("unchanged") == unchanged);
    assert(scene.Bounds(retained).width == 80);
    assert(input->Find(retained)->bounds.width == 50);
    assert(!Has(scene.PendingDirty(), Dirty::Layout));
    const auto layouts = scene.GetRenderStats().layouts;
    Build(scene);
    assert(scene.GetRenderStats().layouts == layouts);

    const auto committed = scene.TransactionRevision();
    auto cancelled = scene.PrepareBindings({});
    scene.AdvanceRegions(*cancelled, 1, forever);
    cancelled.reset();
    assert(scene.TransactionRevision() == committed);
    std::string diagnostic;
    assert(!prism::tests::ApplyBindingsForTest(
        scene, {{"width", 100.0}, {"label", std::string("reject")}}, &diagnostic));
    assert(!diagnostic.empty() && scene.TransactionRevision() == committed);
    assert(scene.Bounds(retained).width == 80);
    auto stale = scene.PrepareBindings({});
    scene.SetBinding("width", 90.0);
    assert(!scene.IsCurrent(*stale) && !scene.CommitRegions(*stale, {}));
}

void CheckCombinedLimits()
{
    Scene scene(Layout(), Shape);
    assert(scene.SetViewport({300, 200}));
    Build(scene);
    const auto revision = scene.TransactionRevision();
    auto large = Box(50, 30);
    large.children.resize(8192, Box(1, 1));
    const RegionUpdate too_many{"first", std::move(large)};
    assert(!prism::tests::MountRegionsForTest(scene, std::span(&too_many, 1), {}));
    auto deep = Box(1, 1);
    for (int i = 0; i < 64; ++i) {
        auto parent = Box(1, 1);
        parent.children.push_back(std::move(deep));
        deep = std::move(parent);
    }
    const RegionUpdate too_deep{"first", std::move(deep)};
    assert(!prism::tests::MountRegionsForTest(scene, std::span(&too_deep, 1), {}));
    auto effects = Box(50, 30);
    for (int i = 0; i < 9; ++i) {
        auto effect = Box(10, 10);
        effect.properties.push_back({DslProperty::BackdropBlur, 2.0});
        effects.children.push_back(std::move(effect));
    }
    const RegionUpdate too_effective{"first", std::move(effects)};
    assert(!prism::tests::MountRegionsForTest(scene, std::span(&too_effective, 1), {}));
    assert(scene.TransactionRevision() == revision && !scene.RegionMounted("first"));
    auto invalid = Action("invalid");
    invalid.properties.push_back({DslProperty::Width, -1.0});
    const RegionUpdate bad_property{"first", std::move(invalid)};
    assert(!prism::tests::MountRegionsForTest(scene, std::span(&bad_property, 1), {}));
    assert(scene.IsVisible({3, 1}));
}
} // namespace

int main()
{
    CheckConstruction();
    CheckStableMount();
    CheckPublishedIdentityIndices();
    CheckAuthoredStateIsolation();
    CheckEditorProjection();
    CheckLayoutCacheIsolation();
    CheckRetainedEditorPublication();
    CheckRollback();
    CheckLatestStateAndTheme();
    CheckBatchOrderAndDetached();
    CheckShapingFailure();
    CheckCandidateProvenance();
    CheckStructuralRollback();
    CheckLayoutPreparationDoesNotAuthorizeCommit();
    CheckPreparedLayoutReuse();
    CheckPreparedImageRefresh();
    CheckBudgetedProjection();
    CheckFrozenRegionBindings();
    CheckPreparationBudgetAndLifetime();
    CheckExplicitPreparationAndIdentities();
    CheckProjectionDoesNotRetainOwnerCallback();
    CheckBindingOnlyCandidate();
    CheckCombinedLimits();
}
