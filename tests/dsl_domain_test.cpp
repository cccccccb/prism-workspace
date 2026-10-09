#include "fixtures/dsl_module_fixture.hpp"
#include "prism/runtime/dsl_typed_module.hpp"
#include <algorithm>
#include <array>
#include <limits>

using namespace module_test;

namespace {
const ModuleId custom{"Test.Loading"};
const std::array names{"Plan", "Model", "Unit"};

DomainDescriptor Alias(unsigned index)
{
    const std::array standard{"Interface", "Binding", "Component"};
    auto descriptor = *StandardDslCatalog()->FindDomain(standard[index]);
    descriptor.key = {custom, {index + 1}};
    descriptor.name = names[index];
    for (auto &field : descriptor.fields) {
        field.name = "f" + std::to_string(static_cast<unsigned>(field.role));
        if (field.role == DomainFieldRole::BindingType) {
            field.value_type = ValueTypeKey{custom, {4}};
        } else if (field.role == DomainFieldRole::Phase) {
            field.value_type = ValueTypeKey{custom, {5}};
        }
    }
    return descriptor;
}

CatalogBuilder Builder(unsigned invalid_enum = 0)
{
    CatalogBuilder builder;
    RegisterStandardDsl(builder);
    builder.AddModule({custom, {{"Prism.Core"}, {"Prism.Loading"}}});
    auto binding = *StandardDslCatalog()->FindValueType({{"Prism.Loading"}, {4}});
    binding.key = {custom, {4}};
    binding.name = "ValueKind";
    for (auto &member : binding.members) {
        member.value = "kind" + std::to_string(*member.semantic_code);
    }
    builder.AddValueType(binding);
    auto phase = *StandardDslCatalog()->FindValueType({{"Prism.Loading"}, {5}});
    phase.key = {custom, {5}};
    phase.name = "Stage";
    phase.members = {{"Now", std::string("now"), 0}, {"Later", std::string("later"), 1}};
    if (invalid_enum == 1) {
        phase.members.front().semantic_code = 2;
    } else if (invalid_enum == 2) {
        phase.members.front().semantic_code.reset();
    } else if (invalid_enum == 3) {
        phase.members.back().value = phase.members.front().value;
    }
    builder.AddValueType(phase);
    return builder;
}

CatalogLease Custom(bool reversed = false, bool changed = false)
{
    auto builder = Builder();
    for (unsigned n = 0; n < 3; ++n) {
        auto descriptor = Alias(reversed ? 2 - n : n);
        if (changed && descriptor.strategy == DomainStrategy::LoadComponent) {
            descriptor.fields.back().max_items = 64;
        }
        if (reversed) {
            std::reverse(descriptor.fields.begin(), descriptor.fields.end());
            std::reverse(descriptor.children.begin(), descriptor.children.end());
            for (auto &field : descriptor.fields) {
                std::reverse(field.cases.begin(), field.cases.end());
            }
        }
        builder.AddDomain(descriptor);
    }
    return builder.Freeze();
}

ResolvedModuleLease GraphOf(std::string source, CatalogLease catalog = StandardDslCatalog())
{
    ModuleIndexBuilder index(catalog);
    index.AddProvider(std::make_shared<const MemorySourceProvider>(
        SourceProviderId{"domain"},
        std::map<std::string, std::string>{{"Main.prism", std::move(source)},
                                           {"Values.prism", R"(import Prism.Core as Core;
export const Layout: Core.String = "layout.prism";
export const Initial: Core.Number = 0.25;
export const First: Core.String = "first";)"}}));
    std::vector<ModuleId> dependencies{{"Prism.Core"}, {"Prism.Controls"}, {"Prism.Loading"}};
    if (catalog->FindDomain(Alias(0).key)) {
        dependencies.push_back(custom);
    }
    const ModuleEntryRequest entry{"Master", "Main.prism#Main"};
    return ResolveModules(index.Freeze(), {{"App"}, {"domain"}, "", dependencies},
                          std::span(&entry, 1), Context());
}

constexpr auto standard = R"(import Prism.Loading as Load;
import Prism.Core as Core;
import "./Values.prism" as Values;
export document Main {
    Load.Interface(layout: Values.Layout) {
        Load.Binding(initial: Values.Initial, name:"progress", type:Load.BindingType.Number)
        Load.Component(id:Values.First, source:"first.prism", phase:Load.Phase.Critical)
        Load.Component(id:"later", source:"later.prism", phase:Load.Phase.Deferred,
                       after:[Values.First])
    }
})";

constexpr auto alias = R"(import Test.Loading as Load;
import "./Values.prism" as Values;
export document Main {
    Load.Plan(f0: Values.Layout) {
        Load.Model(f3: Values.Initial, f1:"progress", f2:Load.ValueKind.Number)
        Load.Unit(f4:Values.First, f5:"first.prism", f6:Load.Stage.Now)
        Load.Unit(f4:"later", f5:"later.prism", f6:Load.Stage.Later, f7:[Values.First])
    }
})";

std::string Replace(std::string text, std::string_view from, std::string_view to)
{
    const auto at = text.find(from);
    assert(at != text.npos);
    text.replace(at, from.size(), to);
    return text;
}

template <typename F> void CatalogReject(F operation)
{
    try {
        operation();
    } catch (const CatalogError &) {
        return;
    }
    assert(false);
}

template <typename F> void DomainReject(F operation)
{
    try {
        operation();
    } catch (const DomainBindingError &error) {
        assert(error.Span().source.value && error.Span().begin.line);
        return;
    }
    assert(false);
}

void CheckSharedLowering()
{
    const auto catalog = Custom();
    assert(catalog->FindDomain(catalog->Identity(Alias(0).key))->name == "Plan");
    const auto plan = CompileLoadPlan(R"(Plan(f0:"layout.prism") {
        Model(f3:"",f1:"label",f2:"kind3")
        Unit(f4:"first",f5:"first.prism",f6:"now")
        Unit(f4:"later",f5:"later.prism",f6:"later",f7:["first"])
    })",
                                      {"Master", "Main.prism", {}}, "/package", catalog);
    assert(plan.version == 2 && !plan.legacy);
    assert(plan.bindings[0].type == LoadBindingType::String);
    assert(std::get<std::string>(plan.bindings[0].initial).empty());
    assert(plan.components[1].phase == LoadPhase::Deferred);
    assert(IsInterfaceSource("Plan", {}, catalog));
    assert(!IsInterfaceSource("Unit", {}, catalog));

    auto graph = GraphOf(alias, catalog);
    auto ir = BindModule(graph);
    const auto *main = ir->Declaration(ir->Entries()[0].declaration);
    assert(!main->root && main->domain && main->loading);
    assert(main->domain->key == Alias(0).key);
    assert(main->loading->layout_path == plan.layout_path);
    assert(main->loading->bindings[0].type == LoadBindingType::Number);
    assert(std::get<double>(main->loading->bindings[0].initial) == .25);
    assert(main->loading->components[1].after == std::vector<std::string>{"first"});
    auto retained = main->domain;
    graph.reset();
    ir.reset();
    const auto lowered = LoadingDomainHandler({{1}, "retained"}).Lower(*retained);
    assert(lowered.components.size() == 2);

    const auto lock =
        DecodeModuleLock(EncodeModuleLock(CreateModuleLock(*GraphOf(alias, catalog))));
    VerifyModuleLock(lock, *GraphOf(alias, catalog));
    assert(CatalogContentDigest(*catalog) == CatalogContentDigest(*Custom(true)));
    assert(CatalogContentDigest(*catalog) != CatalogContentDigest(*Custom(false, true)));
    const auto normal = BindModule(GraphOf(standard));
    assert(normal->Declaration(normal->Entries()[0].declaration)->loading->components.size() == 2);
}

void CheckContracts()
{
    for (unsigned variation = 0; variation < 8; ++variation) {
        CatalogReject([variation] {
            auto builder = Builder();
            auto descriptor = Alias(1);
            switch (variation) {
            case 0:
                descriptor.fields.pop_back();
                break;
            case 1:
                descriptor.fields.back().cases.pop_back();
                break;
            case 2:
                descriptor.fields.front().required = false;
                break;
            case 3:
                descriptor.fields.back().selector = DomainFieldRole::Name;
                break;
            case 4:
                descriptor.fields.front().contract.string_limit = 129;
                break;
            case 5:
                descriptor.root = true;
                break;
            case 6:
                descriptor.children = {DomainStrategy::LoadComponent};
                break;
            case 7:
                descriptor.name = "ValueKind";
                break;
            }
            builder.AddDomain(descriptor);
            builder.Freeze();
        });
    }
    for (const auto &text :
         {Replace(standard, "Values.Initial", "true"),
          Replace(standard, "Load.BindingType.Number", "Load.Phase.Critical"),
          Replace(standard, "layout: Values.Layout", "layout: \"../escape\""),
          Replace(standard, "after:[Values.First]", "after:[Values.First,Values.First]"),
          Replace(standard, "after:[Values.First]", "after:[\"missing\"]"),
          Replace(standard, "phase:Load.Phase.Deferred", "phase:Load.Phase.Critical"),
          Replace(standard, "layout: Values.Layout", "version:2,layout: Values.Layout"),
          Replace(standard, "export document Main",
                  R"(component Illegal() {
    Load.Interface(layout:"x") {
        Load.Component(id:"a",source:"a",phase:Load.Phase.Critical)
    }
}
export document Main)"),
          Replace(standard, "export document Main", "export document Main(progress:Core.Number)"),
          Replace(standard, "Load.Interface", "Load.Component")}) {
        // A critical dependent is legal, so make its prerequisite deferred too.
        auto attempt = text;
        if (text == Replace(standard, "phase:Load.Phase.Deferred", "phase:Load.Phase.Critical")) {
            attempt = Replace(attempt, "source:\"first.prism\", phase:Load.Phase.Critical",
                              "source:\"first.prism\", phase:Load.Phase.Deferred");
        }
        Reject([&] { BindModule(GraphOf(attempt)); }, ModuleErrorCode::InvalidSemantic);
    }
    Reject([&] { GraphOf(Replace(standard, "export document Main", "export component Main()")); },
           ModuleErrorCode::InvalidEntry);
    try {
        BindModule(GraphOf(Replace(standard, "layout: Values.Layout", "layout: \"../escape\"")));
        assert(false);
    } catch (const ModuleError &error) {
        assert(error.Code() == ModuleErrorCode::InvalidSemantic);
        assert(error.Origin().uri.find("Main.prism") != std::string::npos);
        assert(error.Span().begin.line > 1);
    }
    auto syntax = ParseSyntax(R"(Interface(layout:"x") {
        Component(id:"a",source:"a",phase:"critical")
    })",
                              {{9}, "limits.prism"});
    LiteralDomainValues values(StandardDslCatalog());
    DomainBindingLimits limits;
    limits.nodes = 1;
    DomainReject([&] {
        DomainBinder(StandardDslCatalog(), {{9}, "limits.prism"}, limits).Bind(syntax, values);
    });
    limits = {};
    limits.depth = 0;
    DomainReject([&] {
        DomainBinder(StandardDslCatalog(), {{9}, "limits.prism"}, limits).Bind(syntax, values);
    });
    limits = {};
    limits.literal_bytes = 1;
    DomainReject([&] {
        DomainBinder(StandardDslCatalog(), {{9}, "limits.prism"}, limits).Bind(syntax, values);
    });
    limits = {};
    limits.values = 1;
    DomainReject([&] {
        DomainBinder(StandardDslCatalog(), {{9}, "limits.prism"}, limits).Bind(syntax, values);
    });
    ModuleBindingLimits module_limits;
    module_limits.nodes = 1;
    Reject([&] { BindModule(GraphOf(standard), {}, module_limits); }, ModuleErrorCode::Budget);
}
} // namespace

int main()
{
    CheckSharedLowering();
    CheckContracts();
}
