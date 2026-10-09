#include "fixtures/dsl_module_fixture.hpp"
#include "prism/runtime/dsl_typed_module.hpp"
#include <algorithm>
#include <type_traits>
using namespace module_test;

namespace {
const std::string Imports = "import Prism.Core as C; import Prism.Controls as UI; ";

ResolvedModuleLease Resolve(std::string source, std::map<std::string, std::string> files = {},
                            CatalogLease catalog = StandardDslCatalog())
{
    files["app/Main.prism"] = std::move(source);
    ModuleIndexBuilder builder(std::move(catalog));
    builder.AddProvider(std::make_shared<const MemorySourceProvider>(
        SourceProviderId{"typed"}, std::move(files), "memory://typed"));
    const ModuleEntryRequest entry{"Master", "Main.prism#Main"};
    const auto index = builder.Freeze();
    ApplicationModule app{{"App"}, {"typed"}, "app", {{"Prism.Core"}, {"Prism.Controls"}}};
    if (index->Find({"Example"})) {
        app.dependencies.push_back({"Example"});
    }
    return ResolveModules(index, std::move(app), std::span(&entry, 1), Context());
}

TypedModuleLease Bind(std::string_view body, ModuleBindingLimits limits = {})
{
    return BindModule(Resolve(Imports + std::string(body)), {}, limits);
}

const TypedDeclaration &Named(const TypedModuleIR &ir, std::string_view name)
{
    const auto declarations = ir.Declarations();
    const auto found = std::find_if(declarations.begin(), declarations.end(),
                                    [name](const auto &decl) { return decl.name == name; });
    assert(found != declarations.end());
    return *found;
}

const TypedExpression &Property(const TypedModuleIR &ir, const TypedNode &node, DslProperty slot)
{
    const auto found =
        std::find_if(node.properties.begin(), node.properties.end(), [slot](const auto &property) {
            return property.property.native_slot == slot;
        });
    assert(found != node.properties.end());
    assert(ir.Catalog()->FindProperty(found->property.property)->target == slot);
    return found->expression;
}

void CheckMultiFileAndLifetime()
{
    auto graph = Resolve(Imports + R"(import "./Panel.prism" as Local;
const Width: C.Number = Local.Gap;
export document Main(title:C.String="Notes", progress:C.Number) {
    UI.HStack(align:C.Align.center) {
        Local.Panel($title, width:Width)
        UI.Text($title)
        UI.Progress(value:$progress)
    }
})",
                         {{"app/Panel.prism", Imports + R"(export const Gap:C.Number=16;
export component Panel(title:C.String, width:C.Number=Gap, content:C.Nodes=[]) {
    UI.Text($title, width:$width)
})"}});
    const auto source = graph->Entries().front().symbol.source;
    assert(
        graph->Resolve(source, {"title", {}}, graph->Entries().front().symbol.declaration).kind ==
        ModuleSymbolKind::Parameter);
    std::weak_ptr<const ResolvedModuleGraph> old = graph;
    const auto ir = BindModule(graph);
    assert(ir->Context().compiler_digest == graph->Context().compiler_digest);
    assert(ir->CatalogDigest() == CatalogContentDigest(*ir->Catalog()));
    graph.reset();
    assert(old.expired()); // No source AST/Provider graph required by the IR.
    static_assert(std::is_const_v<TypedModuleLease::element_type>);
    assert(ir->Sources().size() == 2 &&
           ir->Sources().front().source->bytes.find("Main") != std::string::npos);
    const auto &main = Named(*ir, "Main");
    const auto &panel = Named(*ir, "Panel");
    assert(ir->Entries().size() == 1 && ir->Entries().front().declaration == main.identity);
    assert(ir->Declaration(panel.identity) == &panel);
    assert(main.kind == ModuleSymbolKind::Document && main.parameters.size() == 2);
    assert(!main.parameters.back().default_value);
    assert(std::get<std::string>(
               std::get<PropertyValue>(main.parameters.front().default_value->value)) == "Notes");
    assert(std::holds_alternative<EmptyNodes>(panel.parameters.back().default_value->value));
    const auto &call = main.root->children.front();
    assert(std::get<DeclarationRef>(call.target) == panel.identity && call.arguments.size() == 3);
    const auto model = std::get<ModelSlotRef>(call.arguments.front().expression.value);
    assert(model.owner == main.identity && model.index == 0);
    assert(call.arguments.front().parameter.owner == panel.identity);
    assert(std::get<double>(std::get<ConstantRef>(call.arguments[1].expression.value).value) == 16);
    const auto width = std::get<ParameterRef>(Property(*ir, *panel.root, DslProperty::Width).value);
    assert(width.owner == panel.identity && width.index == 1);
    const auto align = std::get<EnumValueRef>(Property(*ir, *main.root, DslProperty::Align).value);
    assert(align.type == ir->Catalog()->FindValueType(ModuleId{"Prism.Core"}, "Align")->key);
    assert(std::get<std::string>(align.value) == "center");
    assert(std::get<double>(std::get<PropertyValue>(
               Property(*ir, *main.root, DslProperty::Spacing).value)) == 8);
    assert(std::get<ModelSlotRef>(Property(*ir, main.root->children[2], DslProperty::Value).value)
               .index == 1);
}

void CheckModuleExports()
{
    auto files = Files();
    files["app/ui/Main.prism"] = Imports + R"(import org.example.widgets as W;
export document Main(title:C.String="Notes") { W.Section($title) })";
    files["widgets/ui/Section.prism"] =
        Imports + R"(export component PublicSection(title:C.String) { UI.Text($title) })";
    files["widgets/prism.module.json"] =
        R"({"id":"org.example.widgets","requires":[{"module":"Prism.Core"},{"module":"Prism.Controls"}],"exports":[{"name":"Section","kind":"component","source":"ui/Section.prism","symbol":"PublicSection"}],"resources":[]})";
    auto app = Application();
    app.dependencies.push_back({"Prism.Core"});
    const ModuleEntryRequest entry{"Master", "ui/Main.prism#Main"};
    const auto ir = BindModule(ResolveModules(Index(files), app, std::span(&entry, 1), Context()));
    const auto &main = Named(*ir, "Main");
    const auto &target = Named(*ir, "PublicSection");
    assert(std::get<DeclarationRef>(main.root->target) == target.identity);
    assert(target.identity.module.value == "org.example.widgets");
    assert(target.identity.source != main.identity.source);
}

void CheckDefaultsAndRegisteredTypes()
{
    const auto ir = Bind(R"(const Forward:C.Number=After; const After:C.Number=24;
component Item(size:C.Number=Forward) { UI.Text("x", width:$size) }
export document Main { UI.HStack { Item() Item(size:32) } })");
    const auto &main = Named(*ir, "Main");
    assert(std::get<double>(
               std::get<ConstantRef>(main.root->children[0].arguments[0].expression.value).value) ==
           24);
    assert(std::get<double>(std::get<PropertyValue>(
               main.root->children[1].arguments[0].expression.value)) == 32);
    assert(std::holds_alternative<ParameterRef>(
        Property(*ir, *Named(*ir, "Item").root, DslProperty::Width).value));
    const auto themed = Bind("export document Main { UI.Text(\"x\", foreground:\"@fg\") }");
    assert(std::get<BoundThemeValue>(
               Property(*themed, *Named(*themed, "Main").root, DslProperty::Foreground).value)
               .name == "fg");

    CatalogBuilder builder;
    RegisterStandardDsl(builder);
    builder.AddModule({{"Example"}, {}});
    auto port = *StandardDslCatalog()->FindValueType(ModuleId{"Prism.Core"}, "Number");
    port.key = {{"Example"}, {1}};
    port.name = "Port";
    port.contract.min_value = 1;
    port.contract.max_value = 65535;
    builder.AddValueType(port);
    const auto custom = BindModule(Resolve(Imports + R"(import Example as E;
component Meter(port:E.Port=80) { UI.Text("x", width:$port) }
export document Main { Meter(443) })",
                                           {}, builder.Freeze()));
    assert(Named(*custom, "Meter").parameters.front().type == port.key);
    Reject(
        [&] {
            BindModule(Resolve(
                Imports +
                    R"(import Example as E; export document Main(port:E.Port=0) { UI.Text("x") })",
                {}, builder.Freeze()));
        },
        ModuleErrorCode::InvalidSemantic);
}

void CheckSemanticFailures()
{
    for (const auto body :
         {"export document Main { UI.Text($missing) }",
          "export document Main(title:C.Number) { UI.Text($title) }",
          "export document Main(items:C.Nodes=[]) { UI.Text(\"x\") }",
          "const Bad:UI.Text=1; export document Main { UI.Text(\"x\") }",
          "const A:C.Number=B; const B:C.Number=A; export document Main { UI.Text(\"x\") }",
          "const Bad:C.Color=\"@fg\"; export document Main { UI.Text(\"x\") }",
          "component P(x:C.String) { UI.Text($x) } export document Main { P() }",
          "component P(x:C.String) { UI.Text($x) } export document Main { P(4) }",
          "component P(x:C.String) { UI.Text($x) } export document Main { P(\"x\", x:\"y\") }",
          "component P(x:C.String) { UI.Text($x) } export document Main { P(other:\"x\") }",
          "component P() { UI.Text($title) } export document Main(title:C.String) { P() }",
          "component A() { B() } component B() { A() } export document Main { A() }",
          "export document Main { UI.HStack(align:C.Justify.center) {} }",
          "export document Main(align:C.Justify=C.Justify.center) { UI.HStack(align:$align) {} }",
          "const A:C.Justify=C.Justify.center; export document Main { UI.HStack(align:A) {} }",
          "export document Main { UI.Progress(value:2) }",
          "export document Main { UI.Image() }",
          "export document Main { UI.Text(\"x\", text:\"y\") }",
          "export document Main { UI.Text(\"x\").state(when:true) }",
          "component P() { UI.Text(\"x\") } export document Main { P { UI.Text(\"y\") } }",
          "export document Main { UI.Text(\"x\") { UI.Text(\"y\") } }",
          "export document Main { Main() }",
          "export document Main(title:C.String=[1]) { UI.Text(\"x\") }"}) {
        Reject([body] { Bind(body); }, ModuleErrorCode::InvalidSemantic);
    }
    Reject([] { Bind("export document Main(C:C.String) { UI.Text(\"x\") }"); },
           ModuleErrorCode::Shadowing);
    Reject([] { Bind("export document Main { UI.HStack(align:C.Align.bad) {} }"); },
           ModuleErrorCode::UnknownSymbol);
    Reject([] { Bind("export document Main { UI.Text(Unknown) }"); },
           ModuleErrorCode::UnknownSymbol);
    try {
        Bind("export document Main(title:C.Number) { UI.Text($title) }");
        assert(false);
    } catch (const ModuleError &error) {
        assert(error.Origin().uri == "memory://typed/app/Main.prism");
        assert(error.Span().source.value == 1 &&
               error.Span().end.offset > error.Span().begin.offset);
        assert(error.Message().find("type differs") != std::string::npos);
    }
}

void CheckBudgetsAndCancellation()
{
    const auto body = "component P(x:C.String=\"abcdef\") { UI.Text($x) } export document Main { "
                      "UI.HStack { P() P() } }";
    ModuleBindingLimits limits;
    limits.literal_bytes = 12;
    Reject([&] { Bind(body, limits); }, ModuleErrorCode::Budget); // Includes copied defaults.
    limits = {};
    limits.nodes = 1;
    Reject([&] { Bind(body, limits); }, ModuleErrorCode::Budget);
    limits = {};
    limits.declarations = 1;
    Reject([&] { Bind(body, limits); }, ModuleErrorCode::Budget);
    limits = {};
    limits.expressions = 1;
    Reject([&] { Bind(body, limits); }, ModuleErrorCode::Budget);
    limits = {};
    limits.depth = 1;
    Reject(
        [&] {
            Bind("component A() { UI.Text(\"x\") } component B() { A() } export document Main { "
                 "B() }",
                 limits);
        },
        ModuleErrorCode::Budget);
    limits = {};
    limits.depth = 2;
    // A previously checked short path must not hide a longer path through that component.
    Reject(
        [&] {
            Bind("component A() { UI.Text(\"x\") } component B() { A() } component Cc() { B() } "
                 "export document Main { Cc() }",
                 limits);
        },
        ModuleErrorCode::Budget);
    // Siblings are not recursion depth.
    assert(Bind("component A() { UI.Text(\"x\") } export document Main { UI.HStack { A() A() A() "
                "A() A() } }",
                limits));
    const auto graph = Resolve(Imports + "export document Main { UI.Text(\"x\") }");
    std::stop_source cancel;
    cancel.request_stop();
    try {
        BindModule(graph, cancel.get_token());
        assert(false);
    } catch (const SourceError &error) {
        assert(error.Code() == SourceErrorCode::Cancelled);
    }
}
} // namespace

int main()
{
    CheckMultiFileAndLifetime();
    CheckModuleExports();
    CheckDefaultsAndRegisteredTypes();
    CheckSemanticFailures();
    CheckBudgetsAndCancellation();
}
