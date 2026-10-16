#include "prism/runtime/region_transaction.hpp"
#include "prism/runtime/scene_construction.hpp"
#include "support/paint_commands.hpp"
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
    auto candidate = scene->PrepareRegions(std::span(&update, 1), {});
    assert(scene->TransactionRevision() == revision); // focus/pointer do not stale a candidate
    const contracts::Color green{10, 180, 30, 255};
    assert(scene->CommitRegions(
        *candidate, {{"retained_color", green}, {"new_width", 23.0}, {"not_mounted_yet", true}}));
    assert(scene->RootId() == root && scene->RegionId("first") == first);
    assert(scene->RegionId("second") == second && scene->RegionMounted("first"));
    assert(!scene->RegionMounted("second"));
    assert(scene->FocusedAction() == "retained");
    assert(!scene->SetPointer({10, 10}));
    assert(!scene->IsVisible(removed) && scene->Bounds(removed) == contracts::LogicalRect{});
    assert(scene->IsVisible(retained));
    assert(candidate->Consumed());
    assert(!scene->CommitRegions(*candidate, {}));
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
    assert(scene->MountRegions(std::span(&other, 1), {}));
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
    auto candidate = scene.PrepareRegions(std::span(&good, 1), {});
    assert(!scene.CommitRegions(*candidate, {{"retained_color", std::string("bad")}}, &diagnostic));
    assert(!diagnostic.empty());
    assert(scene.GetRenderStats() == stats && scene.TransactionRevision() == revision);
    assert(scene.PixelsRevision() == pixels && scene.Bounds({3, 1}) == bounds);
    assert(scene.FocusedAction() == "old-first" && !scene.RegionMounted("first"));
    const RegionUpdate unknown{"missing", Action("new")};
    assert(!scene.MountRegions(std::span(&unknown, 1), {}, &diagnostic));
    const RegionUpdate duplicate[] = {good, good};
    assert(!scene.MountRegions(duplicate, {}, &diagnostic));
    assert(scene.GetRenderStats() == stats && scene.TransactionRevision() == revision);
    assert(scene.CommitRegions(*candidate, {}));
    assert(!scene.FocusedAction()); // only removed placeholder focus is cleared
    Build(scene);
    assert(!scene.MountRegions(std::span(&good, 1), {}, &diagnostic));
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
    auto candidate = scene.PrepareRegions(std::span(&update, 1), {});
    const auto revision = scene.TransactionRevision();
    assert(scene.SetProperty({1, 1}, DslProperty::Width, 75.0));
    assert(!scene.CommitRegions(*candidate, {}));
    theme.generation = 2;
    theme.colors.front().value = {150, 20, 100, 255};
    assert(scene.ApplyTheme(theme));
    candidate = scene.PrepareRegions(std::span(&update, 1), {});
    assert(scene.CommitRegions(*candidate, {}));
    auto list = Build(scene);
    assert(HasColor(list, theme.colors.front().value));
    assert(scene.Bounds({1, 1}).width == 75); // unbound property survives mount and theme

    const auto stats = scene.GetRenderStats();
    const auto before = scene.PixelsRevision();
    assert(!scene.Preflight({{"retained_color", 3.0}}));
    assert(scene.GetRenderStats() == stats && scene.PixelsRevision() == before);
    const contracts::Color projected{1, 2, 3, 255};
    assert(scene.Preflight({{"retained_color", projected}, {"future_key", false}}));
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
    auto candidate = scene.PrepareRegions(updates, {});
    assert(candidate->PrepareLayout({}));
    assert(scene.CommitRegions(*candidate, {}));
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
    assert(!rollback.MountRegions(bad, {}));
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
    assert(!scene.MountRegions(std::span(&update, 1), {}, &diagnostic));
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
    auto candidate = foreign.PrepareRegions(std::span(&update, 1), {});
    assert(!scene.CommitRegions(*candidate, {}, &diagnostic));
    assert(!diagnostic.empty() && !candidate->Consumed());
    assert(scene.GetRenderStats() == stats && scene.PixelsRevision() == pixels);
    assert(scene.TransactionRevision() == revision && !scene.RegionMounted("first"));
    // Only binding projection is public; callers cannot replace retained descriptors.
    candidate = scene.PrepareRegions(std::span(&update, 1), {});
    const contracts::Color projected{50, 180, 70, 255};
    assert(candidate->PrepareLayout({{"retained_color", projected}}));
    assert(scene.CommitRegions(*candidate, {{"retained_color", projected}}));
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
        assert(!scene.MountRegions(std::span(&update, 1), {}, &diagnostic));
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
    assert(scene.MountRegions(std::span(&valid, 1), {}));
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
    auto candidate = scene.PrepareRegions(std::span(&update, 1), {});

    assert(candidate->PrepareLayout({}));
    assert(Has(candidate->Preview().PendingDirty(), Dirty::Paint));
    assert(!scene.CommitRegions(*candidate, {}));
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
    auto candidate = scene.PrepareRegions(std::span(&update, 1), {});
    assert(candidate->PrepareLayout({}));
    const auto prepared_calls = shape_calls;
    assert(scene.CommitRegions(*candidate, {}));
    // Command validation must not shape an unchanged, already measured tree.
    assert(shape_calls == prepared_calls);
    Build(scene);

    candidate = scene.PrepareRegions(std::span(&update, 1), {}, true);
    assert(candidate->PrepareLayout({}));
    const auto before_changed_binding = shape_calls;
    assert(scene.CommitRegions(*candidate, {{"text", std::string("changed")}}));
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
    auto candidate = scene.PrepareRegions(std::span(&update, 1), {});
    assert(candidate->PrepareLayout({}));
    const auto revision = scene.TransactionRevision();
    assert(scene.ImageReady({9}, {40, 50}));
    assert(scene.TransactionRevision() == revision);
    assert(scene.CommitRegions(*candidate, {}));
    // Inspect committed geometry before the next live Build can repair it.
    assert(scene.Bounds({6, 1}).width == 40);
    assert(scene.Bounds({6, 1}).height == 50);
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
    assert(prepared->PrepareLayout({{"width", 41.0}}));
    // Candidate projection remains private until commit, even with shared metadata.
    assert(scene.ActionAt({10, 40}) == "old-first");
    assert(scene.CommitRegions(*prepared, {{"width", 41.0}}));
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
    assert(!prepared->Advance(1, std::chrono::steady_clock::time_point::max()));
    assert(prepared->ConstructedNodes() == 1 && !owner->RegionMounted("first"));
    owner.reset();
    bool rejected = false;
    try {
        prepared->Advance(1, std::chrono::steady_clock::time_point::max());
    } catch (const std::logic_error &) {
        rejected = true;
    }
    assert(rejected);

    Scene scene(Layout(), Shape);
    scene.SetViewport({300, 200});
    prepared = scene.PrepareRegions(std::span(&update, 1), {});
    const auto deadline = std::chrono::steady_clock::now();
    assert(!prepared->Advance(1, deadline) && prepared->ConstructedNodes() == 0);
    while (!prepared->Ready()) {
        const auto before = prepared->ConstructedNodes();
        prepared->Advance(1, std::chrono::steady_clock::time_point::max());
        assert(prepared->ConstructedNodes() == before + 1);
    }
    assert(scene.CommitRegions(*prepared, {}));
    assert(prepared->Consumed() && !scene.CommitRegions(*prepared, {}));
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
    assert(!scene.MountRegions(std::span(&too_many, 1), {}));
    auto deep = Box(1, 1);
    for (int i = 0; i < 64; ++i) {
        auto parent = Box(1, 1);
        parent.children.push_back(std::move(deep));
        deep = std::move(parent);
    }
    const RegionUpdate too_deep{"first", std::move(deep)};
    assert(!scene.MountRegions(std::span(&too_deep, 1), {}));
    auto effects = Box(50, 30);
    for (int i = 0; i < 9; ++i) {
        auto effect = Box(10, 10);
        effect.properties.push_back({DslProperty::BackdropBlur, 2.0});
        effects.children.push_back(std::move(effect));
    }
    const RegionUpdate too_effective{"first", std::move(effects)};
    assert(!scene.MountRegions(std::span(&too_effective, 1), {}));
    assert(scene.TransactionRevision() == revision && !scene.RegionMounted("first"));
    auto invalid = Action("invalid");
    invalid.properties.push_back({DslProperty::Width, -1.0});
    const RegionUpdate bad_property{"first", std::move(invalid)};
    assert(!scene.MountRegions(std::span(&bad_property, 1), {}));
    assert(scene.IsVisible({3, 1}));
}
} // namespace

int main()
{
    CheckConstruction();
    CheckStableMount();
    CheckRollback();
    CheckLatestStateAndTheme();
    CheckBatchOrderAndDetached();
    CheckShapingFailure();
    CheckCandidateProvenance();
    CheckStructuralRollback();
    CheckLayoutPreparationDoesNotAuthorizeCommit();
    CheckPreparedLayoutReuse();
    CheckPreparedImageRefresh();
    CheckFrozenRegionBindings();
    CheckPreparationBudgetAndLifetime();
    CheckCombinedLimits();
}
