#include "fixtures/dsl_module_fixture.hpp"
#include "prism/runtime/dsl_component_expansion.hpp"
#include <algorithm>
#include <set>
#include <type_traits>
using namespace module_test;

namespace {
const std::string Imports = "import Prism.Core as C; import Prism.Controls as U; ";

TypedModuleLease Bind(std::string body, std::map<std::string, std::string> files = {},
                      CatalogLease catalog = StandardDslCatalog())
{
    files["app/Main.prism"] = Imports + body;
    ModuleIndexBuilder builder(std::move(catalog));
    builder.AddProvider(std::make_shared<const MemorySourceProvider>(
        SourceProviderId{"expand"}, std::move(files), "memory://expand"));
    auto index = builder.Freeze();
    ApplicationModule app{{"App"}, {"expand"}, "app", {{"Prism.Core"}, {"Prism.Controls"}}};
    if (index->Find({"Example"})) {
        app.dependencies.push_back({"Example"});
    }
    const ModuleEntryRequest request{"Master", "Main.prism#Main"};
    return BindModule(ResolveModules(index, std::move(app), std::span(&request, 1), Context()));
}

ExpandedComponentLease Expand(TypedModuleLease ir, ComponentExpansionLimits limits = {})
{
    const auto entry = ir->Entries().front().declaration;
    return ExpandComponent(std::move(ir), entry, {}, limits);
}

ExpandedComponentLease Expand(std::string source, ComponentExpansionLimits limits = {})
{
    return Expand(Bind(std::move(source)), limits);
}

const ExpandedProperty &Property(const ExpandedNode &node, DslProperty slot)
{
    const auto found =
        std::find_if(node.properties.begin(), node.properties.end(),
                     [slot](const auto &p) { return p.property.native_slot == slot; });
    assert(found != node.properties.end());
    return *found;
}

template <typename T> const T &Literal(const ExpandedNode &node, DslProperty slot)
{
    return std::get<T>(std::get<PropertyValue>(Property(node, slot).value));
}

void CheckIdentity(const ExpandedNode &node, std::set<std::size_t> &ids, std::size_t &expected)
{
    assert(node.id.value == expected++);
    assert(ids.insert(node.id.value).second);
    for (const auto &child : node.children) {
        CheckIdentity(child, ids, expected);
    }
}

void CheckMultiFileAndLifetime()
{
    auto ir = Bind(R"(import "./Panel.prism" as P;
export document Main(title:C.String="Notes", progress:C.Number=0.5) {
    U.VStack {
        P.Panel($title, 16) { U.Text($title) U.Progress(value:$progress) }
        P.Panel("Local", 24, content:[U.Text("Tail"), U.Icon("music")])
    }
})",
                   {{"app/Panel.prism", Imports + R"(
export const Gap:C.Number=8;
component Heading(title:C.String) { U.Text($title) }
export component Panel(title:C.String, width:C.Number=Gap, content:C.Nodes=[]) {
    U.Card(width:$width) { Heading($title) C.Content($content) }
})"}});
    const auto entry = ir->Entries().front().declaration;
    std::weak_ptr<const TypedModuleIR> weak = ir;
    const auto expanded = Expand(ir);
    const auto second = Expand(ir);
    ir.reset();
    assert(!weak.expired() && expanded->Module()->Declaration(entry));
    static_assert(std::is_const_v<ExpandedComponentLease::element_type>);
    assert(expanded->Entry() == entry && expanded->NodeCount() == 9);
    const auto &root = expanded->Root();
    assert(root.children.size() == 2);
    const auto &one = root.children[0];
    const auto &two = root.children[1];
    assert(one.instance != two.instance && one.children.size() == 3 && two.children.size() == 3);
    assert(Literal<double>(one, DslProperty::Width) == 16);
    assert(Literal<double>(two, DslProperty::Width) == 24);
    assert(std::get<ModelSlotRef>(Property(one.children[0], DslProperty::Text).value).owner ==
           entry);
    assert(std::get<ModelSlotRef>(Property(one.children[1], DslProperty::Text).value).owner ==
           entry);
    assert(std::get<ModelSlotRef>(Property(one.children[2], DslProperty::Value).value).index == 1);
    assert(Literal<std::string>(two.children[0], DslProperty::Text) == "Local");
    assert(Literal<std::string>(two.children[1], DslProperty::Text) == "Tail");
    assert(Literal<std::string>(two.children[2], DslProperty::Icon) == "music");
    assert(expanded->Instances().size() == 7);
    for (std::size_t i = 0; i < expanded->Instances().size(); ++i) {
        const auto &instance = expanded->Instances()[i];
        const auto &other = second->Instances()[i];
        assert(instance.id.value == i + 1 && instance.id == other.id);
        assert(instance.parent == other.parent && instance.node_path == other.node_path);
        assert(instance.role == other.role && instance.declaration == other.declaration);
    }
    const auto &panel = expanded->Instances()[1];
    assert(panel.arguments.size() == 2 &&
           std::holds_alternative<ModelSlotRef>(panel.arguments[0].value));
    std::set<std::size_t> ids;
    std::size_t expected = 1;
    CheckIdentity(root, ids, expected);
}

void CheckProjectionScope()
{
    const auto result = Expand(R"(
component Item(title:C.String) { U.Text($title) }
component Repeat(title:C.String, content:C.Nodes=[]) {
    U.VStack { U.Text($title) C.Content($content) C.Content($content) }
}
component Outer(title:C.String) { Repeat("Inside") { Item($title) } }
export document Main { U.VStack { Outer("Caller") Outer("Other") } }
)");
    const auto &one = result->Root().children[0];
    const auto &two = result->Root().children[1];
    assert(Literal<std::string>(one.children[0], DslProperty::Text) == "Inside");
    assert(Literal<std::string>(one.children[1], DslProperty::Text) == "Caller");
    assert(Literal<std::string>(one.children[2], DslProperty::Text) == "Caller");
    assert(one.children[1].id != one.children[2].id);
    assert(one.children[1].instance != one.children[2].instance);
    assert(Literal<std::string>(two.children[1], DslProperty::Text) == "Other");

    // Finite nesting through caller-owned content is not template recursion.
    assert(Expand(R"(component P(content:C.Nodes=[]) { U.Card { C.Content($content) } }
export document Main { P { P { U.Text("nested") } } })")
               ->NodeCount() == 3);
    // Forwarding preserves the original caller environment.
    assert(Expand(R"(component P(content:C.Nodes=[]) { U.Card { C.Content($content) } }
component Q(content:C.Nodes=[]) { P($content) }
export document Main(title:C.String="Caller") { Q { U.Text($title) } })")
               ->NodeCount() == 2);
    assert(Expand(R"(component P(content:C.Nodes) { U.Card { C.Content($content) } }
export document Main { P {} })")
               ->NodeCount() == 1);
    assert(Expand(R"(const Empty:C.Nodes=[];
component P(content:C.Nodes=Empty) { U.Card { C.Content($content) } }
export document Main { P() })")
               ->NodeCount() == 1);
}

void CheckSourceModuleExport()
{
    auto files = Files();
    files["app/ui/Main.prism"] = Imports + R"(import org.example.widgets as W;
export document Main(title:C.String="Notes") { U.VStack { W.Section($title) W.Section("Other") } })";
    files["widgets/ui/Section.prism"] = Imports + R"(
export component PublicSection(title:C.String) { U.Text($title) })";
    files["widgets/prism.module.json"] =
        R"({"id":"org.example.widgets","requires":[{"module":"Prism.Core"},{"module":"Prism.Controls"}],"exports":[{"name":"Section","kind":"component","source":"ui/Section.prism","symbol":"PublicSection"}],"resources":[]})";
    auto app = Application();
    app.dependencies.push_back({"Prism.Core"});
    const ModuleEntryRequest entry{"Master", "ui/Main.prism#Main"};
    const auto expanded =
        Expand(BindModule(ResolveModules(Index(files), app, std::span(&entry, 1), Context())));
    assert(expanded->Root().children.size() == 2);
    assert(expanded->Instances()[1].declaration.module.value == "org.example.widgets");
    assert(expanded->Instances()[1].id != expanded->Instances()[2].id);
    assert(Literal<std::string>(expanded->Root().children[1], DslProperty::Text) == "Other");
}

void CheckRegisteredProjection()
{
    CatalogBuilder builder;
    RegisterStandardDsl(builder);
    builder.AddModule({{"Example"}, {{"Prism.Core"}}});
    auto content = *StandardDslCatalog()->FindType(ModuleId{"Prism.Core"}, "Content");
    content.key = {{"Example"}, {1}};
    content.name = "Insert";
    builder.AddType(content);
    auto ir = Bind(R"(import Example as E;
component P(items:C.Nodes=[]) { U.Card { E.Insert($items) } }
export document Main { P { U.Text("registered") } })",
                   {}, builder.Freeze());
    assert(Expand(ir)->NodeCount() == 2);
    assert(CatalogContentDigest(*builder.Freeze()) != CatalogContentDigest(*StandardDslCatalog()));

    for (unsigned change = 0; change < 5; ++change) {
        CatalogBuilder invalid;
        RegisterStandardDsl(invalid);
        invalid.AddModule({{"Example"}, {{"Prism.Core"}, {"Prism.Controls"}}});
        auto bad = content;
        if (change == 0) {
            bad.content_type.reset();
        } else if (change == 1) {
            bad.content_type = ValueTypeKey{{"Prism.Core"}, {1}};
        } else if (change == 2) {
            bad.allows_children = true;
        } else if (change == 3) {
            bad.properties.push_back(NativePropertyKey(DslProperty::Width));
        } else {
            bad.lowering = TypeLowering::Native;
        }
        invalid.AddType(bad);
        try {
            invalid.Freeze();
            assert(false);
        } catch (const CatalogError &error) {
            assert(error.Code() == CatalogErrorCode::InvalidDescriptor);
        }
    }
    try {
        PrepareComponent("Content([])");
        assert(false);
    } catch (const LoadFailure &) {
    }
}

void CheckSubstitutionValidation()
{
    for (
        const auto source : {
            R"(component P(x:C.Number) { U.Progress(value:$x) } export document Main { P(2) })",
            R"(component P(x:C.Number) { U.Text("x", font:$x) } export document Main { P(0) })",
            R"(component P(x:C.Number) { U.Progress(value:$x) } export document Main(x:C.Number=2) { P($x) })",
            R"(component P(x:C.Number) { U.Visual().state(when:C.StateCondition.hovered, scope:C.StateScope.target, opacity:$x) }
export document Main { U.InteractionTarget { P(2) } })",
            R"(component P(x:C.Number) { U.Visual().state(when:C.StateCondition.hovered, scope:C.StateScope.target, opacity:$x) }
export document Main(x:C.Number=0.5) { U.InteractionTarget { P($x) } })",
            R"(component P() { U.InteractionTarget {} }
export document Main { U.Card { U.Visual { P() } } })",
            R"(component P() { U.Visual().state(when:C.StateCondition.hovered, scope:C.StateScope.target, opacity:0.5) }
export document Main { U.Card { P() } })",
            R"(component P() { U.Visual {} } export document Main { P() })",
            R"(component P(m:C.String) { U.Card(material:$m) {
U.Contour { U.Move(x:0,y:0) U.Line(x:10,y:0) U.Line(x:10,y:10) U.Line(x:0,y:10) } } }
export document Main { P("window") })",
        }) {
        Reject([source] { Expand(source); }, ModuleErrorCode::InvalidSemantic);
    }
    const auto valid = Expand(
        R"(component P(x:C.Number) { U.Visual().state(when:C.StateCondition.hovered, scope:C.StateScope.target, opacity:$x) }
export document Main { U.InteractionTarget { P(0.5) } })");
    const auto &state =
        std::get<ExpandedStateExtension>(valid->Root().children[0].extensions[0].value);
    assert(std::get<double>(std::get<PropertyValue>(state.properties[0].value)) == 0.5);
    const auto themed = Expand(R"(component P(x:C.Number) { U.Text("x", font:$x) }
export document Main { P("@font.body") })");
    assert(std::get<BoundThemeValue>(Property(themed->Root(), DslProperty::Font).value).name ==
           "font.body");

    CatalogBuilder builder;
    RegisterStandardDsl(builder);
    builder.AddModule({{"Example"}, {{"Prism.Core"}}});
    auto narrow = *StandardDslCatalog()->FindValueType(ModuleId{"Prism.Core"}, "Number");
    narrow.key = {{"Example"}, {1}};
    narrow.name = "Ratio";
    narrow.contract.min_value = 0;
    narrow.contract.max_value = 1;
    builder.AddValueType(narrow);
    const auto catalog = builder.Freeze();
    Reject(
        [&] {
            Expand(Bind(R"(import Example as E;
component P(x:E.Ratio) { U.Text("unused") }
export document Main(x:C.Number=2) { P($x) })",
                        {}, catalog));
        },
        ModuleErrorCode::InvalidSemantic);
    const auto retained = Expand(Bind(R"(import Example as E;
component P(x:E.Ratio) { U.Text("unused") }
export document Main(x:C.Number=0.5) { P($x) })",
                                      {}, catalog));
    assert(retained->Instances()[1].arguments.size() == 1);
    assert(std::get<ModelSlotRef>(retained->Instances()[1].arguments[0].value).index == 0);
}

void CheckSyntaxAndBinderFailures()
{
    for (
        const auto source : {
            R"(component P(a:C.Nodes=[], b:C.Nodes=[]) { U.Text("x") } export document Main { P() })",
            R"(component P(c:C.Nodes=[]) { U.Card { C.Content($c) } } export document Main { P(c:[]) {} })",
            R"(component P() { U.Card {} } export document Main { P {} })",
            R"(component P(c:C.Nodes=[]) { U.Card { C.Content($c) } } export document Main { P(c:[1]) })",
            R"(component P(c:C.Nodes=[]) { U.Card { C.Content($c) } } export document Main { P(c:[Missing()]) })",
            R"(export document Main { U.Card { C.Content() } })",
            R"(export document Main { U.Card { C.Content(value:[]) } })",
            R"(export document Main { U.Card { C.Content([]) {} } })",
            R"(export document Main { U.Card { C.Content([]).width(10) } })",
            R"(component A(c:C.Nodes=[]) { U.Card { C.Content($c) B() } }
component B() { A { U.Text("cycle") } } export document Main { A() })",
        }) {
        try {
            Bind(source);
            assert(false);
        } catch (const ModuleError &) {
        }
    }
    Reject([] { Expand("export document Main { C.Content([]) }"); },
           ModuleErrorCode::InvalidSemantic);
    Reject([] { Expand("export document Main { C.Content([U.Text(\"one\"),U.Text(\"two\")]) }"); },
           ModuleErrorCode::InvalidSemantic);
}

void CheckBudgetsAndDiagnostics()
{
    const auto ir = Bind(R"(component P(c:C.Nodes=[]) { U.Card { C.Content($c) C.Content($c) } }
export document Main { P { U.Text("long content") } })");
    for (unsigned limit = 0; limit < 7; ++limit) {
        ComponentExpansionLimits limits;
        if (limit == 0) {
            limits.nodes = 2;
        }
        if (limit == 1) {
            limits.instances = 2;
        }
        if (limit == 2) {
            limits.steps = 2;
        }
        if (limit == 3) {
            limits.expressions = 1;
        }
        if (limit == 4) {
            limits.depth = 1;
        }
        if (limit == 5) {
            limits.literal_bytes = 1;
        }
        if (limit == 6) {
            limits.output_bytes = 1;
        }
        Reject([&] { Expand(ir, limits); }, ModuleErrorCode::Budget);
    }
    std::stop_source cancelled;
    cancelled.request_stop();
    try {
        ExpandComponent(ir, ir->Entries().front().declaration, cancelled.get_token());
        assert(false);
    } catch (const SourceError &error) {
        assert(error.Code() == SourceErrorCode::Cancelled);
    }
    const auto diagnostic = Bind(R"(import "./Meter.prism" as M;
export document Main { M.Meter(2) })",
                                 {{"app/Meter.prism", Imports + R"(
export component Meter(x:C.Number) { U.Progress(value:$x) })"}});
    try {
        Expand(diagnostic);
        assert(false);
    } catch (const ModuleError &error) {
        assert(error.Origin().uri == "memory://expand/app/Main.prism");
        assert(error.Span().end.offset > error.Span().begin.offset);
        assert(error.Message().find("Meter#") != std::string::npos);
        assert(error.Message().find("Main#") != std::string::npos);
    }

    // Shared templates and repeated empty projections still consume a finite step budget.
    std::string body = "component P(c:C.Nodes=[]) { U.Card {";
    for (unsigned i = 0; i < 40; ++i) {
        body += " C.Content($c)";
    }
    body += " } } export document Main { P { U.Text(\"x\") } }";
    ComponentExpansionLimits limits;
    limits.nodes = 16;
    Reject([&] { Expand(body, limits); }, ModuleErrorCode::Budget);
    limits = {};
    limits.instances = 16;
    Reject([&] { Expand(body, limits); }, ModuleErrorCode::Budget);
}
} // namespace

int main()
{
    CheckMultiFileAndLifetime();
    CheckProjectionScope();
    CheckSourceModuleExport();
    CheckRegisteredProjection();
    CheckSubstitutionValidation();
    CheckSyntaxAndBinderFailures();
    CheckBudgetsAndDiagnostics();
    std::cout << "Typed component expansion checks passed\n";
}
