#include "fixtures/dsl_module_fixture.hpp"
#include "prism/runtime/dsl_frontend.hpp"
#include "prism/runtime/dsl_typed_module.hpp"
#include <algorithm>
#include <utility>
using namespace module_test;

namespace {
const ModuleId module{"Test.Extensions"};

CatalogBuilder Builder()
{
    CatalogBuilder builder;
    RegisterStandardDsl(builder);
    builder.AddModule({module, {{"Prism.Core"}}});
    return builder;
}

ExtensionDescriptor Alias(std::string_view name, unsigned id = 1)
{
    auto descriptor = *StandardDslCatalog()->FindExtension(name);
    descriptor.key = {module, {id}};
    descriptor.name = "custom" + std::to_string(id);
    for (auto &field : descriptor.fields) {
        field.name = "arg" + std::to_string(static_cast<unsigned>(field.role));
    }
    return descriptor;
}

template <typename F>
void CatalogReject(F operation, CatalogErrorCode code = CatalogErrorCode::InvalidDescriptor)
{
    try {
        operation();
    } catch (const CatalogError &error) {
        assert(error.Code() == code);
        return;
    }
    assert(false);
}

template <typename F> void SemanticReject(F operation, std::string_view message)
{
    try {
        operation();
    } catch (const LoadFailure &error) {
        assert(error.Diagnostic().message.find(message) != std::string::npos);
        return;
    }
    assert(false);
}

ResolvedModuleLease GraphOf(CatalogLease catalog, std::string source)
{
    ModuleIndexBuilder index(std::move(catalog));
    index.AddProvider(std::make_shared<const MemorySourceProvider>(
        SourceProviderId{"extensions"},
        std::map<std::string, std::string>{{"Main.prism", std::move(source)}}));
    const ModuleEntryRequest entry{"Master", "Main.prism#Main"};
    return ResolveModules(
        index.Freeze(), {{"App"}, {"extensions"}, "", {{"Prism.Core"}, {"Prism.Controls"}, module}},
        std::span(&entry, 1), Context());
}

void CheckRegisteredNamesAndFields()
{
    auto builder = Builder();
    auto state = Alias("state");
    state.name = "react";
    auto condition = *StandardDslCatalog()->FindValueType(ModuleId{"Prism.Core"}, "StateCondition");
    condition.key = {module, {1}};
    condition.name = "Condition";
    condition.contract.accepted_strings = {"over"};
    condition.members = {
        {"over", std::string{"over"}, static_cast<unsigned>(StateCondition::Hovered)}};
    builder.AddValueType(condition);
    for (auto &field : state.fields) {
        if (field.role == ExtensionFieldRole::Condition) {
            field.name = "condition";
            field.value_type = condition.key;
        }
        if (field.role == ExtensionFieldRole::Scope) {
            field.name = "owner";
        }
    }
    builder.AddExtension(state);
    auto transition = Alias("transition", 2);
    transition.name = "animate";
    builder.AddExtension(transition);
    auto gesture = Alias("gesture", 3);
    gesture.name = "drag";
    builder.AddExtension(gesture);
    const auto catalog = builder.Freeze();
    assert(catalog->FindExtension(catalog->Identity(state.key))->name == "react");
    const auto prepared = PrepareComponent(R"(InteractionTarget {
        Visual(scaleX:1).react(condition:"over",owner:"target",scaleX:1.2)
        .animate(arg2:"scaleX",arg3:120,arg4:"easeOutCubic")
    }.drag(arg6:"go"))",
                                           {}, catalog);
    const auto &visual = prepared.Root().children.front();
    assert(visual.state_rules[0].condition == StateCondition::Hovered);
    assert(visual.state_rules[0].properties ==
           (std::vector<PropertyAssignment>{{DslProperty::ScaleX, 1.2}}));
    assert(visual.transitions[0].duration_ms == 120 &&
           visual.transitions[0].easing == prism::animation::Easing::EaseOutCubic);
    assert(prepared.Root().gesture->action == "go" && prepared.Root().gesture->threshold == 6);
    const auto blueprint = LinkComponent(prepared);
    assert(blueprint.children[0].state_rules == visual.state_rules);

    auto graph = GraphOf(
        catalog,
        R"(import Prism.Core as C; import Prism.Controls as UI; import Test.Extensions as Fx;
const Timing:C.Number=160;
component Panel(scale:C.Number=1.3) {
    UI.Visual().Fx.react(condition:Fx.Condition.over,owner:C.StateScope.target,scaleX:$scale)
        .Fx.animate(arg2:"scaleX",arg3:Timing,arg4:C.Easing.easeInOutCubic)
}
export document Main { UI.InteractionTarget { Panel() }.Fx.drag(arg6:"go",arg7:12) })");
    const auto lock = CreateModuleLock(*graph);
    assert(DecodeModuleLock(EncodeModuleLock(lock)) == lock);
    VerifyModuleLock(lock, *graph);
    std::weak_ptr<const ResolvedModuleGraph> parsed = graph;
    const auto ir = BindModule(graph);
    graph.reset();
    assert(parsed.expired());
    const auto panel = std::find_if(ir->Declarations().begin(), ir->Declarations().end(),
                                    [](const auto &item) { return item.name == "Panel"; });
    assert(panel != ir->Declarations().end());
    const auto &typed_state = std::get<TypedStateExtension>(panel->root->extensions[0].value);
    assert(typed_state.condition == StateCondition::Hovered &&
           panel->root->extensions[0].key == state.key);
    assert(std::get<ParameterRef>(typed_state.properties[0].expression.value).owner ==
           panel->identity);
    const auto &timing = std::get<BoundTransitionExtension>(panel->root->extensions[1].value);
    assert(timing.spec.duration_ms == 160 && timing.property.native_slot == DslProperty::ScaleX);
    assert(std::get<GestureSpec>(
               ir->Declaration(ir->Entries()[0].declaration)->root->extensions[0].value)
               .threshold == 12);

    SemanticReject(
        [&] {
            PrepareComponent("InteractionTarget { "
                             "Visual().react(condition:\"over\",owner:\"target\",scaleX:1.2).state("
                             "when:\"hovered\",scope:\"target\",scaleX:1.3) }",
                             {}, catalog);
        },
        "duplicate state condition property");
    SemanticReject(
        [&] {
            PrepareComponent("InteractionTarget().drag(arg6:\"go\").gesture(action:\"go\")", {},
                             catalog);
        },
        "one InteractionTarget");
    SemanticReject(
        [&] {
            PrepareComponent("InteractionTarget { "
                             "Visual().animate(arg2:\"scaleX\",arg3:100,arg4:\"linear\")."
                             "transition(property:\"scaleX\",motion:\"control.hover\") }",
                             {}, catalog);
        },
        "duplicate transition property");
}

void CheckSchemaBoundaries()
{
    for (unsigned i = 0; i < 11; ++i) {
        auto builder = Builder();
        auto descriptor = Alias("transition");
        if (i == 0) {
            descriptor.fields.pop_back();
        }
        if (i == 1) {
            descriptor.fields[0].name = descriptor.fields[1].name;
        }
        if (i == 2) {
            descriptor.fields[1].integer = false;
        }
        if (i == 3) {
            descriptor.fields[1].contract.max_value = 10001;
        }
        if (i == 4) {
            descriptor.fields[0].contract.sources |= SourceBit(ValueSource::Model);
        }
        if (i == 5) {
            descriptor.fields[2].value_type.reset();
        }
        if (i == 6) {
            descriptor.kinds.push_back(Kind::InteractionTarget);
        }
        if (i == 7) {
            descriptor.name = "bad.name";
        }
        if (i == 8) {
            descriptor.fields[0].required = false;
        }
        if (i == 9) {
            descriptor.fields[0].integer = true;
        }
        if (i == 10) {
            descriptor.fields[2].contract.sources |= SourceBit(ValueSource::Model);
        }
        builder.AddExtension(descriptor);
        CatalogReject([&] { builder.Freeze(); },
                      i == 1 ? CatalogErrorCode::Duplicate : CatalogErrorCode::InvalidDescriptor);
    }
    auto builder = Builder();
    const auto alias = Alias("state");
    builder.AddExtension(alias);
    builder.AddExtension(alias);
    CatalogReject([&] { builder.Freeze(); }, CatalogErrorCode::Duplicate);
    builder = Builder();
    auto invalid = Alias("state");
    invalid.fields[0].value_type = ValueTypeKey{{"Missing"}, {1}};
    builder.AddExtension(invalid);
    CatalogReject([&] { builder.Freeze(); }, CatalogErrorCode::MissingReference);
    builder = Builder();
    auto condition = *StandardDslCatalog()->FindValueType(ModuleId{"Prism.Core"}, "StateCondition");
    condition.key = {module, {1}};
    condition.name = "Bad";
    condition.members[0].semantic_code = 99;
    builder.AddValueType(condition);
    invalid = Alias("state");
    invalid.fields[0].value_type = condition.key;
    builder.AddExtension(invalid);
    CatalogReject([&] { builder.Freeze(); });
    builder = Builder();
    condition.members[0].semantic_code = static_cast<unsigned>(StateCondition::Hovered);
    condition.members[1].value = condition.members[0].value;
    builder.AddValueType(condition);
    builder.AddExtension(invalid);
    CatalogReject([&] { builder.Freeze(); });
    builder = Builder();
    auto no_default = Alias("gesture");
    no_default.fields.back().contract.default_value.reset();
    builder.AddExtension(no_default);
    CatalogReject([&] { builder.Freeze(); });
}

void CheckTypedFailuresAndScope()
{
    auto builder = Builder();
    const auto catalog = builder.Freeze();
    const std::string imports = "import Prism.Core as C; import Prism.Controls as UI; ";
    for (const auto body :
         {"export document Main { "
          "UI.Progress().transition(property:\"value\",durationMs:1.5,easing:C.Easing.linear) }",
          "export document Main { "
          "UI.Progress().transition(property:\"value\",durationMs:100,motion:\"x\",easing:C.Easing."
          "linear) }",
          "export document Main { UI.InteractionTarget().gesture(action:\"x\",threshold:1025) }",
          "export document Main(scale:C.Number) { UI.InteractionTarget { "
          "UI.Visual().state(when:C.StateCondition.hovered,scope:C.StateScope.target,scaleX:$scale)"
          " } }",
          "export document Main { UI.InteractionTarget { "
          "UI.Visual().state(when:C.StateCondition.hovered,scope:C.StateScope.target,scaleX:1.2)."
          "state(when:C.StateCondition.focused,scope:C.StateScope.target,scaleX:1.3) } }",
          "export document Main { "
          "UI.Progress().transition(property:\"value\",durationMs:100,easing:C.StateCondition."
          "hovered) }"}) {
        Reject([&] { BindModule(GraphOf(catalog, imports + body)); },
               ModuleErrorCode::InvalidSemantic);
    }
    const auto ambiguous_builder = Builder();
    auto b = ambiguous_builder;
    auto duplicate_name = Alias("state");
    duplicate_name.name = "state";
    b.AddExtension(duplicate_name);
    const auto ambiguous = b.Freeze();
    assert(!ambiguous->FindExtension("state"));
    Reject(
        [&] {
            BindModule(GraphOf(
                ambiguous,
                imports +
                    "import Test.Extensions as Fx; export document Main { UI.InteractionTarget { "
                    "UI.Visual().state(when:\"hovered\",scope:\"target\",scaleX:1.2) } }"));
        },
        ModuleErrorCode::UnknownSymbol);
    assert(BindModule(GraphOf(
        ambiguous,
        imports + "import Test.Extensions as Fx; export document Main { UI.InteractionTarget { "
                  "UI.Visual().UI.state(when:\"hovered\",scope:\"target\",scaleX:1.2) } }")));
    const auto graph = GraphOf(catalog, imports + "export document Main { UI.Text(\"x\") }");
    Reject([&] { graph->ResolveExtension(graph->Entries()[0].symbol.source, {"C.state", {}}); },
           ModuleErrorCode::UnknownSymbol);
}

void CheckDigestAndDiagnostics()
{
    auto builder = Builder();
    auto alias = Alias("gesture");
    builder.AddExtension(alias);
    const auto first = builder.Freeze();
    const auto digest = CatalogContentDigest(*first);
    auto reordered = Alias("gesture");
    std::reverse(reordered.fields.begin(), reordered.fields.end());
    builder = Builder();
    builder.AddExtension(reordered);
    assert(CatalogContentDigest(*builder.Freeze()) == digest);
    alias.fields.front().name = "renamed";
    builder = Builder();
    builder.AddExtension(alias);
    assert(CatalogContentDigest(*builder.Freeze()) != digest);
    try {
        PrepareComponent(
            "InteractionTarget { Visual().state(when:\"bad\",scope:\"target\",scaleX:1.2) }",
            {"test", "ui/test.prism", {}});
        assert(false);
    } catch (const LoadFailure &error) {
        assert(error.Diagnostic().span && error.Diagnostic().span->begin.offset > 0);
        assert(error.Diagnostic().source.source_path == "ui/test.prism");
    }
}
} // namespace

int main()
{
    CheckRegisteredNamesAndFields();
    CheckSchemaBoundaries();
    CheckTypedFailuresAndScope();
    CheckDigestAndDiagnostics();
}
