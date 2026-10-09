#include "fixtures/dsl_module_fixture.hpp"
#include "prism/runtime/dsl_frontend.hpp"
#include "prism/runtime/dsl_typed_module.hpp"
#include "prism/runtime/scene.hpp"
#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>

using namespace module_test;

namespace {
const ModuleId module{"Test.Geometry"};
const std::array names{"Shape", "Start", "Edge", "Bend", "Panel"};

CatalogBuilder Builder()
{
    CatalogBuilder builder;
    RegisterStandardDsl(builder);
    builder.AddModule({module, {{"Prism.Core"}, {"Prism.Controls"}}});
    return builder;
}

GeometryDescriptor Alias(unsigned i)
{
    const std::array standard{"Contour", "Move", "Line", "Cubic", "attachedPanel"};
    auto descriptor = *StandardDslCatalog()->FindGeometry(standard[i]);
    descriptor.key = {module, {i + 1}};
    descriptor.name = names[i];
    for (auto &field : descriptor.fields) {
        field.name = "f" + std::to_string(static_cast<unsigned>(field.role));
    }
    if (!i) {
        descriptor.recipes = {{module, {5}}};
    }
    return descriptor;
}

CatalogLease Custom()
{
    auto builder = Builder();
    for (unsigned i = 0; i < names.size(); ++i) {
        builder.AddGeometry(Alias(i));
    }
    return builder.Freeze();
}

ResolvedModuleLease GraphOf(CatalogLease catalog, std::string source)
{
    ModuleIndexBuilder index(std::move(catalog));
    index.AddProvider(std::make_shared<const MemorySourceProvider>(
        SourceProviderId{"geometry"},
        std::map<std::string, std::string>{{"Main.prism", std::move(source)}}));
    const ModuleEntryRequest entry{"Master", "Main.prism#Main"};
    return ResolveModules(index.Freeze(),
                          {{"App"}, {"geometry"}, "", {{"Prism.Core"}, {"Prism.Controls"}, module}},
                          std::span(&entry, 1), Context());
}

template <typename F>
void CatalogReject(F operation, CatalogErrorCode expected = CatalogErrorCode::InvalidDescriptor)
{
    try {
        operation();
    } catch (const CatalogError &error) {
        assert(error.Code() == expected);
        return;
    }
    assert(false);
}

template <typename F> void SemanticReject(F operation)
{
    try {
        operation();
    } catch (const LoadFailure &error) {
        assert(error.Diagnostic().stage == LoadStage::Semantic);
        return;
    }
    assert(false);
}

constexpr auto path = R"(Shape {
    Start(f2:0,f3:0) Edge(f2:80,f3:0) Edge(f2:80,f3:64) Edge(f2:0,f3:64)
})";
constexpr auto panel = R"(Shape(f1:"Panel",f8:12,f9:24,f10:8,f11:"detached",
                              f12:"roundedTriangle"))";

void CheckRegisteredLowering()
{
    const auto catalog = Custom();
    assert(catalog->FindGeometry(catalog->Identity(Alias(0).key))->name == "Shape");
    auto prepared = PrepareComponent("Button(\"x\") { " + std::string(path) + " }", {}, catalog);
    const prism::contracts::Contour rectangle{{{0, 0}, {80, 0}, {80, 64}, {0, 64}}};
    assert(prepared.Root().contour == rectangle);
    assert(prepared.Root().children.size() == 1); // Generated label, no geometry node.
    assert(LinkComponent(prepared).contour == rectangle);
    auto curve = PrepareComponent(R"(Card { Shape {
        Start(f2:0,f3:0) Bend(f4:20,f5:-10,f6:60,f7:-10,f2:80,f3:0)
        Edge(f2:80,f3:64) Edge(f2:0,f3:64)
    } })",
                                  {}, catalog);
    assert(curve.Root().contour->points.size() > 4);
    auto recipe = PrepareComponent("Popup(\"open\") { " + std::string(panel) + " }", {}, catalog);
    assert(recipe.Root().contour_recipe->neck_shape ==
           prism::contracts::PanelNeckShape::RoundedTriangle);
    assert(std::get<double>(recipe.Root().contour_recipe->neck_height) == 8);
    SemanticReject([&] {
        PrepareComponent("Card { " + std::string(path) + std::string(path) + " }", {}, catalog);
    });
    SemanticReject([&] {
        PrepareComponent("Popup(\"open\") { " + std::string(panel) + std::string(path) + " }", {},
                         catalog);
    });
    SemanticReject([&] { PrepareComponent("Card { " + std::string(panel) + " }", {}, catalog); });
    SemanticReject([&] { PrepareComponent("Shape {}", {}, catalog); });
}

void CheckModuleIR()
{
    const auto catalog = Custom();
    auto graph = GraphOf(catalog, R"(import Prism.Core as C; import Prism.Controls as UI;
        import Test.Geometry as Fx;
        const End: C.Number = 80;
        export document Main { UI.VStack {
            UI.Button("Shape") { Fx.Shape(space:"local") {} }
        } }
    )");
    // Aliased fields are also schema-driven in the module path.
    Reject([&] { BindModule(graph); }, ModuleErrorCode::InvalidSemantic);
    graph = GraphOf(catalog, R"(import Prism.Core as C; import Prism.Controls as UI;
        import Test.Geometry as Fx;
        const End: C.Number = 80;
        export document Main { UI.VStack {
            UI.Button("Shape") { Fx.Shape(f0:C.ContourSpace.local) {
                Fx.Start(f2:0,f3:0) Fx.Edge(f2:End,f3:0)
                Fx.Edge(f2:End,f3:64) Fx.Edge(f2:0,f3:64)
            } }
            UI.Popup("open") { Fx.Shape(f1:Fx.Panel,f8:"@panel_radius",f9:24,f10:8,
                f11:C.ContourFallback.detached,f12:C.PanelNeckShape.roundedTriangle) }
        } }
    )");
    auto lock = DecodeModuleLock(EncodeModuleLock(CreateModuleLock(*graph)));
    VerifyModuleLock(lock, *graph);
    const auto root = graph->Entries()[0].symbol;
    const auto locked = lock.modules;
    bool exported = false;
    for (const auto &record : locked) {
        for (const auto &item : record.exports) {
            exported =
                exported || (item.name == "Shape" && item.kind == ModuleSymbolKind::Geometry);
        }
    }
    assert(exported);
    std::weak_ptr<const ResolvedModuleGraph> weak = graph;
    const auto ir = BindModule(graph);
    graph.reset();
    assert(weak.expired());
    const auto &node = *ir->Declaration({root.module, root.source, root.declaration})->root;
    assert(node.children.size() == 2 && node.children[0].children.empty());
    assert(node.children[0].geometry->declaration == Alias(0).key);
    assert(std::get<prism::contracts::Contour>(node.children[0].geometry->value).points.size() ==
           4);
    const auto &recipe = std::get<AttachedPanelRecipe>(node.children[1].geometry->value);
    assert(node.children[1].geometry->recipe == Alias(4).key);
    assert(std::get<ContourThemeNumber>(recipe.radius).name == "panel_radius");
    assert(recipe.neck_shape == prism::contracts::PanelNeckShape::RoundedTriangle);
}

void CheckSchemaRejections()
{
    for (unsigned i = 0; i < 12; ++i) {
        auto builder = Builder();
        auto descriptor = Alias(4);
        if (i == 0) {
            descriptor.fields.pop_back();
        }
        if (i == 1) {
            descriptor.fields[1].name = descriptor.fields[0].name;
        }
        if (i == 2) {
            descriptor.fields[0].contract.max_value = 257;
        }
        if (i == 3) {
            descriptor.fields[0].contract.sources |= SourceBit(ValueSource::Model);
        }
        if (i == 4) {
            descriptor.fields[0].required = false;
        }
        if (i == 5) {
            descriptor.fields[4].contract.default_value.reset();
        }
        if (i == 6) {
            descriptor.fields[4].value_type.reset();
        }
        if (i == 7) {
            descriptor.fields[4].role = GeometryFieldRole::X;
        }
        if (i == 8) {
            descriptor.kinds.push_back(Kind::Box);
        }
        if (i == 9) {
            descriptor.recipes = {{{"Prism.Controls"}, {205}}};
        }
        if (i == 10) {
            descriptor.name = "bad.name";
        }
        if (i == 11) {
            descriptor.fields[4].contract.default_value = std::string{"wrong"};
        }
        builder.AddGeometry(descriptor);
        CatalogReject([&] { builder.Freeze(); },
                      i == 1 ? CatalogErrorCode::Duplicate : CatalogErrorCode::InvalidDescriptor);
    }
    auto builder = Builder();
    builder.AddGeometry(Alias(4));
    builder.AddGeometry(Alias(4));
    CatalogReject([&] { builder.Freeze(); }, CatalogErrorCode::Duplicate);
    builder = Builder();
    auto contour = Alias(0);
    contour.recipes = {{{"Missing"}, {1}}};
    builder.AddGeometry(contour);
    CatalogReject([&] { builder.Freeze(); }, CatalogErrorCode::MissingReference);
    builder = Builder();
    auto recipe = Alias(4);
    recipe.fields[0].name = "f1";
    builder.AddGeometry(recipe);
    builder.AddGeometry(Alias(0));
    CatalogReject([&] { builder.Freeze(); });
    builder = Builder();
    auto neck = *StandardDslCatalog()->FindValueType(ModuleId{"Prism.Core"}, "PanelNeckShape");
    neck.key = {module, {50}};
    neck.name = "Neck";
    neck.members[1].value = neck.members[0].value;
    recipe = Alias(4);
    recipe.fields[4].value_type = neck.key;
    builder.AddValueType(neck);
    builder.AddGeometry(recipe);
    CatalogReject([&] { builder.Freeze(); });
}

void CheckTypedBoundaries()
{
    const auto catalog = Custom();
    const std::string imports =
        "import Prism.Core as C; import Prism.Controls as UI; import Test.Geometry as Fx; ";
    for (const auto source :
         {"export document Main { UI.Card { UI.Line(x:0,y:0) } }",
          "export document Main { UI.Contour {} }",
          "export document Main { UI.Text(\"x\") { UI.Contour {} } }",
          "export document Main { UI.Card { UI.Contour { UI.Move(x:0,y:0) UI.Line(x:8193,y:0) } } "
          "}",
          "export document Main { UI.Card { UI.Contour { UI.Move(x:0,y:0) UI.Line(x:4,y:4) "
          "UI.Line(x:0,y:4) UI.Line(x:4,y:0) } } }",
          "component P(x:C.Number) { UI.Card { UI.Contour { UI.Move(x:$x,y:0) UI.Line(x:4,y:0) "
          "UI.Line(x:0,y:4) } } } export document Main { P(0) }",
          "export document Main { UI.Popup(\"x\") { "
          "UI.Contour(recipe:Fx.Panel,radius:12,neckWidth:24,neckHeight:8,fallback:\"detached\") } "
          "}",
          "export document Main { UI.Card(material:\"window\") { UI.Contour { UI.Move(x:0,y:0) "
          "UI.Line(x:4,y:0) UI.Line(x:0,y:4) } } }",
          "export document Main { UI.InteractionTarget { UI.Visual(sliderPart:\"thumb\") { "
          "UI.Contour { UI.Move(x:0,y:0) UI.Line(x:4,y:0) UI.Line(x:0,y:4) } } } }"}) {
        Reject([&] { BindModule(GraphOf(catalog, imports + source)); },
               ModuleErrorCode::InvalidSemantic);
    }
    const auto graph =
        GraphOf(catalog, imports + "export document Main { UI.Card { UI.Contour { UI.Move(x:0,y:0) "
                                   "UI.Line(x:4,y:0) UI.Line(x:0,y:4) } } }");
    auto limits = ModuleBindingLimits{};
    limits.nodes = 4;
    Reject([&] { BindModule(graph, {}, limits); }, ModuleErrorCode::Budget);
    limits = ModuleBindingLimits{};
    limits.depth = 1;
    Reject([&] { BindModule(graph, {}, limits); }, ModuleErrorCode::Budget);
    auto reordered = Builder();
    for (int i = 4; i >= 0; --i) {
        auto alias = Alias(i);
        std::reverse(alias.fields.begin(), alias.fields.end());
        reordered.AddGeometry(alias);
    }
    assert(CatalogContentDigest(*catalog) == CatalogContentDigest(*reordered.Freeze()));
    auto changed = Builder();
    for (unsigned i = 0; i < names.size(); ++i) {
        auto alias = Alias(i);
        if (i == 4) {
            alias.fields[0].contract.max_value = 20;
        }
        changed.AddGeometry(alias);
    }
    assert(CatalogContentDigest(*catalog) != CatalogContentDigest(*changed.Freeze()));

    auto restricted = Builder();
    auto contour = Alias(0);
    contour.recipes.push_back({{"Prism.Controls"}, {205}});
    contour.fields[1].contract.accepted_strings = {"attachedPanel"};
    restricted.AddGeometry(contour);
    restricted.AddGeometry(Alias(4));
    const auto narrow = restricted.Freeze();
    Reject(
        [&] {
            BindModule(GraphOf(
                narrow, imports + "export document Main { UI.Popup(\"x\") { "
                                  "Fx.Shape(f1:Fx.Panel,f8:12,f9:24,f10:8,f11:\"detached\") } }"));
        },
        ModuleErrorCode::InvalidSemantic);
    assert(BindModule(GraphOf(narrow, imports + "export document Main { UI.Popup(\"x\") { "
                                                "Fx.Shape(f1:UI.attachedPanel,radius:12,neckWidth:"
                                                "24,neckHeight:8,fallback:\"detached\") } }")));
}

prism::runtime::ShapedText Shape(std::string_view text, double font)
{
    return {{}, text.size() * font / 2, font};
}

prism::contracts::ThemeSnapshot Theme(std::uint64_t generation, double radius)
{
    prism::contracts::ThemeSnapshot theme;
    theme.id = "geometry";
    theme.name = "Geometry";
    theme.generation = generation;
    theme.numbers = {{"r", radius}};
    return theme;
}

void CheckRuntimeBounds()
{
    auto builder = Builder();
    auto recipe = Alias(4);
    recipe.fields[0].contract.max_value = 20;
    auto neck = *StandardDslCatalog()->FindValueType(ModuleId{"Prism.Core"}, "PanelNeckShape");
    neck.key = {module, {50}};
    neck.name = "Neck";
    neck.members = {{"rounded", std::string{"rounded"}, 1}};
    neck.contract.accepted_strings = {"rounded"};
    recipe.fields[4].value_type = neck.key;
    recipe.fields[4].contract.default_value = std::string{"rounded"};
    builder.AddValueType(neck);
    builder.AddGeometry(recipe);
    builder.AddGeometry(Alias(0));
    const auto catalog = builder.Freeze();
    const auto prepared = PrepareComponent(R"(VStack {
        Button("Open",action:"open",height:40)
        Popup("open",width:160,height:104) { Shape(f1:"Panel",f8:"@r",f9:24,f10:8,f11:"detached") }
    })",
                                           {}, catalog);
    const auto &bounds = prepared.Root().children[1].contour_recipe->radius_bounds;
    assert(bounds.maximum == 20);
    Scene scene(LinkComponent(prepared), Shape, {}, Theme(1, 12));
    assert(scene.SetViewport({320, 240}));
    assert(scene.Build({1}));
    const auto input = scene.InputGeometry();
    const auto pixels = scene.PixelsRevision();
    std::string error;
    assert(!scene.ApplyTheme(Theme(2, 21), &error));
    assert(error.find("registered number bounds") != std::string::npos);
    assert(scene.ThemeGeneration() == 1 && scene.InputGeometry() == input &&
           scene.PixelsRevision() == pixels);
    assert(scene.ApplyTheme(Theme(2, 18)));
    assert(scene.ThemeGeneration() == 2);
}
} // namespace

int main()
{
    CheckRegisteredLowering();
    CheckModuleIR();
    CheckSchemaRejections();
    CheckTypedBoundaries();
    CheckRuntimeBounds();
}
