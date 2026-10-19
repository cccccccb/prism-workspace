#include "fixtures/dsl_module_fixture.hpp"
#include "fixtures/png_bytes.hpp"
#include "prism/runtime/dsl_component_preparation.hpp"
#include "prism/runtime/load_plan.hpp"
#include "prism/runtime/region_transaction.hpp"
#include "prism/runtime/scene_construction.hpp"
#include "prism/runtime/scene_snapshot.hpp"
#include "support/region_transactions.hpp"
#include <algorithm>
#include <chrono>
#include <type_traits>

using namespace module_test;
using namespace prism;

namespace {
const std::string Imports = "import Prism.Core as C; import Prism.Controls as U; ";

CatalogLease Catalog()
{
    CatalogBuilder builder;
    RegisterStandardDsl(builder);
    builder.AddModule({{"Example"}, {{"Prism.Core"}, {"Prism.Controls"}}});
    auto small = *StandardDslCatalog()->FindValueType(ModuleId{"Prism.Core"}, "Number");
    small.key = {{"Example"}, {1}};
    small.name = "Small";
    small.contract.min_value = 0;
    small.contract.max_value = 30;
    builder.AddValueType(small);
    ValueTypeDescriptor mode;
    mode.key = {{"Example"}, {2}};
    mode.name = "Mode";
    mode.contract.type = DslValueType::String;
    mode.contract.stored_type = StoredValueType::String;
    mode.members = {{"One", std::string("one")}, {"Two", std::string("two")}};
    builder.AddValueType(mode);
    return builder.Freeze();
}

ExpandedComponentLease Expand(std::string body, std::map<std::string, std::string> files = {},
                              CatalogLease catalog = StandardDslCatalog())
{
    files["app/Main.prism"] = Imports + body;
    ModuleIndexBuilder builder(catalog);
    builder.AddProvider(std::make_shared<const MemorySourceProvider>(
        SourceProviderId{"prepare"}, std::move(files), "memory://prepare"));
    auto index = builder.Freeze();
    ApplicationModule app{{"App"}, {"prepare"}, "app", {{"Prism.Core"}, {"Prism.Controls"}}};
    if (index->Find({"Example"})) {
        app.dependencies.push_back({"Example"});
    }
    const ModuleEntryRequest request{"Master", "Main.prism#Main"};
    auto ir = BindModule(ResolveModules(index, app, std::span(&request, 1), Context()));
    return ExpandComponent(ir, ir->Entries().front().declaration);
}

PreparedComponent Prepare(std::string body, CatalogLease catalog = StandardDslCatalog())
{
    return PrepareExpandedComponent(Expand(std::move(body), {}, std::move(catalog)));
}

ShapedText Shape(std::string_view text, double size)
{
    ShapedText result;
    result.width = text.size() * size * 0.5;
    result.height = size;
    return result;
}

template <typename F> void Invalid(F operation)
{
    try {
        operation();
    } catch (const std::exception &error) {
        assert(*error.what());
        return;
    }
    assert(false);
}

void CheckPreparationAndLifetime()
{
    auto expanded = Expand(R"(import "./Button.prism" as B;
import resource "./image.png" as Art;
export document Main(title:C.String="Notes") {
    U.HStack { B.Button($title) B.Button("Other") U.Image(Art) U.Image(Art) }
})",
                           {{"app/image.png", PngBytes()}, {"app/Button.prism", Imports + R"(
export component Button(title:C.String) { U.Button($title,"open").width(80).height(32) })"}});
    std::weak_ptr<const TypedModuleIR> module = expanded->Module();
    std::weak_ptr<const ExpandedComponent> weak = expanded;
    const auto prepared = PrepareExpandedComponent(expanded);
    expanded.reset();
    assert(weak.expired() && module.expired());
    assert(prepared.NodeCount() == 7 && prepared.Images().size() == 1);
    assert(prepared.Root().component_trace->sources.size() == 2);
    assert(prepared.Root().component_trace->instances.size() == 3);
    const auto &first = prepared.Root().children[0];
    const auto &second = prepared.Root().children[1];
    assert(first.origin->instance != second.origin->instance);
    assert(first.origin->span.source != prepared.Root().origin->span.source);
    assert(first.children.back().origin->generated);
    assert(first.children.back().origin->expanded_node == first.origin->expanded_node);
    assert(first.bindings.empty() && first.children.back().bindings.front().name == "title");
    assert(prepared.RetainedBytes() >= prepared.Root().model_contract->RetainedBytes() +
                                           prepared.Root().component_trace->RetainedBytes());
    Invalid([&] { LinkComponent(prepared); });
    int resolutions{};
    auto blueprint = LinkComponent(prepared, [&resolutions](const PreparedImage &image) {
        assert(image.uri == "memory://prepare/app/image.png" && image.resource);
        ++resolutions;
        return contracts::ResourceId{5};
    });
    assert(resolutions == 1 && blueprint.component_trace == prepared.Root().component_trace);
    assert(blueprint.children[0].origin == first.origin);
    Scene scene(std::move(blueprint), Shape);
    assert(scene.CaptureSnapshot(Scene::SnapshotMode::Resolved).nodes[2].text == "Notes");
    assert(scene.SetBinding("title", std::string("Changed")));
    assert(scene.CaptureSnapshot(Scene::SnapshotMode::Resolved).nodes[2].text == "Changed");
    assert(scene.CaptureSnapshot(Scene::SnapshotMode::Resolved).nodes[4].text == "Other");
}

void CheckModelInstallationAndUpdates()
{
    const auto blueprint = LinkComponent(Prepare(R"(import Example as E;
component Limit(unused:E.Small) { U.Card { U.Text("Fixed") } }
export document Main(width:C.Number, progress:C.Number=0.5, mode:E.Mode=E.Mode.One) {
    U.VStack { Limit($width) U.Progress(value:$progress) }
})",
                                                 Catalog()));
    Invalid([&] { Scene scene(blueprint, Shape); });
    Invalid([&] { Scene scene(blueprint, Shape, {}, {}, {{"width", 40.0}}); });
    Invalid([&] { Scene scene(blueprint, Shape, {}, {}, {{"width", std::string("bad")}}); });
    Invalid([&] {
        Scene scene(blueprint, Shape, {}, {}, {{"width", 10.0}, {"mode", std::string("other")}});
    });
    Scene scene(blueprint, Shape, {}, {}, {{"width", 10.0}});
    scene.SetViewport({300, 150});
    assert(scene.Build({1}));
    scene.AcknowledgeComposite();
    const auto pixels = scene.PixelsRevision();
    const auto revision = scene.TransactionRevision();
    assert(scene.AcceptsBinding("width", 20.0) && !scene.AcceptsBinding("width", 40.0));
    assert(scene.SetBinding("width", 20.0));
    assert(scene.TransactionRevision() > revision && scene.PixelsRevision() == pixels);
    assert(!scene.Build({1}));
    assert(!scene.SetBinding("width", 40.0));
    assert(!scene.SetBinding("progress", 2.0));
    assert(scene.AcceptsBinding("mode", std::string("two")));
    assert(!scene.AcceptsBinding("mode", std::string("other")));
    assert(!scene.AcceptsBinding("unknown", 1.0));
    std::string diagnostic;
    const auto before = scene.TransactionRevision();
    assert(!prism::tests::ApplyBindingsForTest(scene, {{"width", 40.0}, {"progress", 0.8}},
                                               &diagnostic));
    assert(!diagnostic.empty() && scene.TransactionRevision() == before);
    assert(scene.CaptureSnapshot(Scene::SnapshotMode::Resolved).nodes.back().value == 0.5);
    assert(prism::tests::ApplyBindingsForTest(scene, {{"width", 25.0}, {"progress", 0.8}},
                                              &diagnostic));
    assert(scene.CaptureSnapshot(Scene::SnapshotMode::Resolved).nodes.back().value == 0.8);
    // A subsequent candidate must retain required model values and unused constraints.
    assert(prism::tests::ApplyBindingsForTest(scene, {}, &diagnostic));
    assert(!scene.SetBinding("width", 31.0));
}

contracts::ThemeSnapshot Theme(double size, std::uint64_t generation = 1)
{
    contracts::ThemeSnapshot theme;
    theme.id = "test";
    theme.name = "Test";
    theme.generation = generation;
    theme.numbers = {{"size", size}};
    return theme;
}

void CheckUnusedThemeObligations()
{
    const auto blueprint = LinkComponent(Prepare(R"(import Example as E;
component Limit(unused:E.Small) { U.Text("Fixed") }
export document Main { Limit("@size") })",
                                                 Catalog()));
    Invalid([&] { Scene scene(blueprint, Shape); });
    Invalid([&] { Scene scene(blueprint, Shape, {}, Theme(50)); });
    Scene scene(blueprint, Shape, {}, Theme(20));
    std::string diagnostic;
    assert(!scene.ApplyTheme(Theme(50, 2), &diagnostic));
    assert(scene.ThemeGeneration() == 1);
    assert(scene.ApplyTheme(Theme(25, 2), &diagnostic));
    assert(scene.ThemeGeneration() == 2);
}

void CheckEditorAndCooperativeConstruction()
{
    const auto prepared = Prepare(R"(export document Main(text:C.String="Notes", action:C.Action) {
    U.TextArea(text:$text,action:$action).width(200).height(80)
})");
    Invalid([&] { Scene scene(LinkComponent(prepared), Shape); });
    SceneConstruction construction(LinkComponent(prepared), Shape, {}, {},
                                   {{"action", std::string("edit")}});
    assert(construction.Advance(1, std::chrono::steady_clock::now() + std::chrono::seconds(1)));
    auto scene = construction.TakeScene();
    assert(scene->CaptureSnapshot(Scene::SnapshotMode::Resolved).nodes[0].text == "Notes");
    assert(scene->SetBinding("text", std::string("Changed")));
    assert(prism::tests::ApplyBindingsForTest(*scene, {}));
}

void CheckRegionContracts()
{
    Blueprint host;
    Blueprint region;
    region.region = "body";
    host.children.push_back(region);
    Scene scene(host, Shape);
    const auto limited = LinkComponent(Prepare(R"(import Example as E;
component Limit(unused:E.Small) { U.Card { U.Text("Limited") } }
export document Main(width:C.Number=10) { Limit($width) })",
                                               Catalog()));
    RegionUpdate update{"body", limited};
    assert(prism::tests::MountRegionsForTest(scene, std::span(&update, 1), {}));
    assert(scene.SetBinding("width", 20.0));
    assert(!scene.SetBinding("width", 40.0));
    const auto revision = scene.TransactionRevision();
    // Replacing can remove a constraint; the current model remains authoritative.
    update.content =
        LinkComponent(Prepare(R"(export document Main(width:C.Number=10) { U.Text("Broad") })"));
    assert(prism::tests::ReplaceRegionsForTest(scene, std::span(&update, 1), {}));
    assert(scene.SetBinding("width", 40.0));
    assert(scene.TransactionRevision() > revision);
    assert(!scene.AcceptsBinding("missing", 1.0));
    update.content = limited;
    assert(!prism::tests::ReplaceRegionsForTest(scene, std::span(&update, 1), {}));
    assert(scene.AcceptsBinding("width", 100.0));
    assert(prism::tests::ReplaceRegionsForTest(scene, std::span(&update, 1), {{"width", 25.0}}));
    auto prepared = scene.PrepareRegions(std::span(&update, 1), {}, true);
    assert(scene.SetBinding("width", 20.0));
    assert(!prism::tests::CommitRegionsForTest(scene, *prepared, {}));
}

void CheckCriticalComposition()
{
    const auto prepared =
        Prepare(R"(export document Main(title:C.String="Notes") { U.Button($title,"open") })");
    const auto plan = CompileLoadPlan(R"(Interface(layout:"layout.prism") {
        Binding(name:"title",type:"string",initial:"Notes")
        Component(id:"Main",source:"main.prism",phase:"critical")
    })",
                                      {}, "/package");
    const auto layout = PrepareLayout(R"(Card { Slot(component:"Main") })", plan);
    const PreparedUnit unit{"Main", prepared};
    const auto composed = ComposeCritical(plan, layout, std::span(&unit, 1));
    const auto &content = composed.Root().children[0].children[0];
    assert(content.property_contract == prepared.Root().property_contract);
    assert(content.model_contract == prepared.Root().model_contract);
    assert(content.component_trace == prepared.Root().component_trace);
    assert(content.origin == prepared.Root().origin);
    Scene scene(LinkComponent(composed), Shape);
    assert(scene.SetBinding("title", std::string("Composed")));
}

void CheckFinalTreeValidation()
{
    // Cross-component expansion must not hide native final-tree constraints.
    for (const auto &body : {
             R"(component Option() { U.Radio(key:"same") }
export document Main { U.RadioGroup { Option() Option() } })",
             R"(export document Main { U.Slider(minimum:10,maximum:5) })",
             R"(component Content() { U.VStack { U.Text("x") } }
export document Main { U.ScrollView { Content() Content() } })"}) {
        const auto prepared = Prepare(body);
        Invalid([&] { Scene scene(LinkComponent(prepared), Shape); });
    }
    Invalid([] {
        Prepare(
            R"(export document Main { U.Card { U.Tooltip("missing").width(100).height(30) } })");
    });
}

void CheckIndependentInteractionInstances()
{
    const auto prepared = Prepare(R"(
component Target(action:C.Action) {
    U.InteractionTarget(action:$action,width:80,height:32) {
        U.Visual(background:#101010FF).width(80).height(32)
          .state(when:"hovered",scope:"target",background:#202020FF)
    }
}
export document Main { U.HStack(spacing:10) { Target("one") Target("two") } })");
    Scene scene(LinkComponent(prepared), Shape);
    scene.SetViewport({200, 40});
    assert(scene.Build({1}));
    const contracts::InputSource pointer{1, 1, 1};
    scene.HandleInput(contracts::PointerMotionEvent{{1}, {20, 10}, 1, pointer});
    scene.ResolveInteractionStyles();
    auto snapshot = scene.CaptureSnapshot(Scene::SnapshotMode::Resolved);
    assert(snapshot.nodes[1].interaction.hovered && !snapshot.nodes[3].interaction.hovered);
    assert(snapshot.nodes[2].style.background == (contracts::Color{32, 32, 32, 255}));
    assert(snapshot.nodes[4].style.background == (contracts::Color{16, 16, 16, 255}));
    scene.HandleInput(contracts::PointerMotionEvent{{1}, {110, 10}, 1, pointer});
    scene.HandleInput(contracts::PointerButtonEvent{{1},
                                                    {110, 10},
                                                    contracts::PointerButton::Primary,
                                                    contracts::ButtonState::Pressed,
                                                    0,
                                                    1,
                                                    pointer});
    const auto released =
        scene.HandleInput(contracts::PointerButtonEvent{{1},
                                                        {110, 10},
                                                        contracts::PointerButton::Primary,
                                                        contracts::ButtonState::Released,
                                                        0,
                                                        1,
                                                        pointer});
    assert(released.activation && released.activation->action == "two");
    assert(!scene.State({1, 1}).hovered && scene.State({3, 1}).hovered);
}

void CheckRegistryDefaults()
{
    const auto prepared = Prepare(R"(export document Main { U.VStack {
        U.Card { U.Text("Default spacing") }
        U.VStack(spacing:2) { U.Text("Explicit spacing") }
    } })");
    const auto spacing = [](const PreparedNode &node) {
        const auto found =
            std::find_if(node.properties.begin(), node.properties.end(),
                         [](const auto &value) { return value.id == DslProperty::Spacing; });
        assert(found != node.properties.end());
        return std::get<double>(found->value);
    };
    assert(spacing(prepared.Root()) == 8);
    assert(spacing(prepared.Root().children[0]) == 8);
    assert(spacing(prepared.Root().children[1]) == 2);
}

void CheckBudgetsAndCancellation()
{
    const auto expanded = Expand(R"(export document Main { U.Button("One","one") })");
    ComponentPreparationLimits limits;
    limits.nodes = 1;
    Invalid([&] { PrepareExpandedComponent(expanded, {}, limits); });
    limits.nodes = 8192;
    limits.depth = 1;
    Invalid([&] { PrepareExpandedComponent(expanded, {}, limits); });
    limits.depth = 64;
    limits.retained_bytes = 16;
    Invalid([&] { PrepareExpandedComponent(expanded, {}, limits); });
    std::stop_source stop;
    stop.request_stop();
    try {
        PrepareExpandedComponent(expanded, stop.get_token());
        assert(false);
    } catch (const LoadFailure &error) {
        assert(error.Diagnostic().stage == LoadStage::Cancelled && error.Diagnostic().span);
    }
    // The 8192 expansion budget also includes labels introduced in preparation.
    std::string source = "export document Main { U.VStack {";
    for (unsigned i = 0; i < 4096; ++i) {
        source += "U.Button(\"x\",\"x\") ";
    }
    source += "} }";
    auto many = Expand(source);
    assert(many->NodeCount() == 4097);
    Invalid([&] { PrepareExpandedComponent(many); });
}
} // namespace

int main()
{
    CheckPreparationAndLifetime();
    CheckModelInstallationAndUpdates();
    CheckUnusedThemeObligations();
    CheckEditorAndCooperativeConstruction();
    CheckRegionContracts();
    CheckCriticalComposition();
    CheckFinalTreeValidation();
    CheckIndependentInteractionInstances();
    CheckRegistryDefaults();
    CheckBudgetsAndCancellation();
    std::cout << "Typed component preparation and owner model contracts passed\n";
}
