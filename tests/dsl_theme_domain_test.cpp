#include "fixtures/domain_author.hpp"
#include "fixtures/dsl_module_fixture.hpp"
#include "fixtures/resource_root.hpp"
#include "prism/runtime/dsl_typed_module.hpp"
#include "prism/theme/compiler.hpp"
#include <algorithm>
#include <array>
#include <fstream>
#include <iterator>

using namespace module_test;
using namespace prism;

namespace {
const ModuleId custom{"Test.Theme"};
const std::array names{"Style",   "Metric",  "Ink",     "Colors",
                       "Surface", "Spacing", "Widgets", "Frame"};

std::string Read()
{
    std::ifstream input(tests::ResourceRoot() / "themes/glass/theme.prism");
    assert(input);
    return tests::DomainBody({std::istreambuf_iterator<char>(input), {}}, "D");
}

std::string Replace(std::string text, std::string_view before, std::string_view after)
{
    const auto at = text.find(before);
    assert(at != text.npos);
    text.replace(at, before.size(), after);
    return text;
}

std::string All(std::string text, std::string_view before, std::string_view after)
{
    for (auto at = text.find(before); at != text.npos; at = text.find(before, at + after.size())) {
        text.replace(at, before.size(), after);
    }
    return text;
}

CatalogLease Custom(unsigned invalid = 0, bool reversed = false)
{
    CatalogBuilder builder;
    RegisterStandardDsl(builder);
    builder.AddModule({custom, {{"Prism.Core"}, {"Prism.Theme"}}});
    for (const auto &native : StandardDslCatalog()->ValueTypes()) {
        if (native.key.module != ModuleId{"Prism.Theme"}) {
            continue;
        }
        auto type = native;
        type.key.module = custom;
        for (auto &member : type.members) {
            member.value = type.name + std::to_string(*member.semantic_code);
        }
        if (invalid == 1 && type.name == "Scheme") {
            type.members.front().semantic_code = 9;
        }
        builder.AddValueType(type);
    }
    if (invalid == 6) {
        auto type = *StandardDslCatalog()->FindValueType({"Prism.Core"}, "Number");
        type.key = {custom, {20}};
        type.name = "SmallRadius";
        type.contract.min_value = 0;
        type.contract.max_value = 11;
        builder.AddValueType(type);
    }
    for (const auto &native : StandardDslCatalog()->Domains()) {
        if (native.key.module != ModuleId{"Prism.Theme"}) {
            continue;
        }
        auto descriptor = native;
        descriptor.key.module = custom;
        descriptor.name = names[descriptor.key.symbol.value - 1];
        for (auto &field : descriptor.fields) {
            field.name = "f" + std::to_string(static_cast<unsigned>(field.role));
            if (field.value_type) {
                field.value_type->module = custom;
            }
            if (invalid == 2 && field.role == DomainFieldRole::Radius) {
                field.contract.sources |= SourceBit(ValueSource::Model);
            }
            if (invalid == 5 && field.role == DomainFieldRole::Radius) {
                field.contract.max_value = 11;
            }
            if (invalid == 6 && field.role == DomainFieldRole::Radius) {
                field.value_type = ValueTypeKey{custom, {20}};
            }
            if (invalid == 3 && field.role == DomainFieldRole::Radius) {
                field.contract.max_value = 257;
            }
        }
        if (invalid == 4 && descriptor.root) {
            descriptor.positional.clear();
        }
        if (reversed) {
            std::reverse(descriptor.fields.begin(), descriptor.fields.end());
            std::reverse(descriptor.children.begin(), descriptor.children.end());
        }
        builder.AddDomain(descriptor);
    }
    return builder.Freeze();
}

std::string Alias(std::string source, bool qualified)
{
    std::map<std::string, std::string> fields;
    for (const auto &descriptor : StandardDslCatalog()->Domains()) {
        if (descriptor.key.module != ModuleId{"Prism.Theme"}) {
            continue;
        }
        source = All(source, descriptor.name + "(",
                     (qualified ? "T." : "") + std::string(names[descriptor.key.symbol.value - 1]) +
                         "(");
        for (const auto &field : descriptor.fields) {
            fields[field.name] = "f" + std::to_string(static_cast<unsigned>(field.role));
        }
    }
    for (const auto &[before, after] : fields) {
        source = All(source, before + ":", after + ":");
    }
    for (const auto &type : StandardDslCatalog()->ValueTypes()) {
        if (type.key.module != ModuleId{"Prism.Theme"}) {
            continue;
        }
        for (const auto &descriptor : StandardDslCatalog()->Domains()) {
            if (descriptor.key.module != ModuleId{"Prism.Theme"}) {
                continue;
            }
            for (const auto &field : descriptor.fields) {
                if (field.value_type != type.key) {
                    continue;
                }
                std::vector<std::string> prefixes{
                    "f" + std::to_string(static_cast<unsigned>(field.role)) + ": "};
                if (std::find(descriptor.positional.begin(), descriptor.positional.end(),
                              field.role) != descriptor.positional.end()) {
                    prefixes.push_back(std::string(names[descriptor.key.symbol.value - 1]) + "(");
                }
                for (const auto &member : type.members) {
                    for (const auto &prefix : prefixes) {
                        source =
                            All(source, prefix + "\"" + std::get<std::string>(member.value) + "\"",
                                prefix + "\"" + type.name + std::to_string(*member.semantic_code) +
                                    "\"");
                    }
                }
            }
        }
    }
    return source;
}

ResolvedModuleLease GraphOf(std::string source, CatalogLease catalog)
{
    ModuleIndexBuilder index(catalog);
    index.AddProvider(std::make_shared<const MemorySourceProvider>(
        SourceProviderId{"theme"},
        std::map<std::string, std::string>{
            {"Main.prism", "import Test.Theme as T; import Prism.Core as Core; "
                           "import \"./Values.prism\" as V; export document Main {" +
                               source + "}"},
            {"Values.prism", "import Prism.Core as Core; export const Gap: Core.Number = 14;"}}));
    const ModuleEntryRequest entry{"Theme", "Main.prism#Main"};
    return ResolveModules(index.Freeze(), {{"App"}, {"theme"}, "", {custom, {"Prism.Core"}}},
                          std::span(&entry, 1), Context());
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

template <typename F> void DomainReject(F operation, bool located = true)
{
    try {
        operation();
    } catch (const DomainBindingError &error) {
        assert(!located || (error.Span().source.value && error.Span().begin.line));
        return;
    }
    assert(false);
}

void SharedHandler()
{
    const auto source = Read();
    const auto catalog = Custom();
    auto definition = tests::PrepareLiteralTheme(Alias(source, false), catalog);
    const auto authored = theme::PrepareTheme(
        "import Test.Theme as T; export document Default {" + Alias(source, true) + "}", catalog);
    assert(authored.Root()->key.module == custom && authored.Id() == definition.Id());
    assert(definition.Id() == "glass" && definition.MotionId() == "prism");
    assert(definition.Root()->key.module == custom);
    bool reference = false;
    for (const auto &node : definition.Root()->children) {
        for (const auto &[role, field] : node.fields) {
            reference |= std::holds_alternative<DomainTokenReference>(field.value);
        }
    }
    assert(reference);
    const auto glass = theme::LoadTheme(tests::ResourceRoot() / "themes", "glass", 8);
    ThemeDomainHandler handler({});
    assert(handler.Compile(definition, 8, "dark", &glass.motion) == glass);
    assert(handler.Compile(definition, 9, "light", &glass.motion) ==
           theme::LoadTheme(tests::ResourceRoot() / "themes", "glass", 9, "light"));
    DomainReject([&] { handler.Compile(definition, 0, "dark", nullptr); });
    auto motion = glass.motion;
    motion.id = "other";
    DomainReject([&] { handler.Compile(definition, 0, "dark", &motion); });
    motion = glass.motion;
    motion.transitions.front().duration_ms = 60001;
    DomainReject([&] { handler.Compile(definition, 0, "dark", &motion); });

    auto module_source = Alias(
        Replace(source, "Number(\"outer_gap\", value: 14)", "Number(\"outer_gap\", value: V.Gap)"),
        true);
    module_source = Replace(module_source, "\"Scheme1\"", "T.Scheme.Light");
    auto graph = GraphOf(module_source, catalog);
    auto ir = BindModule(graph);
    const auto *main = ir->Declaration(ir->Entries()[0].declaration);
    assert(main && main->domain && main->theme && !main->loading && !main->root);
    auto retained = *main->theme;
    assert(handler.Compile(retained, 8, "dark", &glass.motion) == glass);
    auto lock = DecodeModuleLock(EncodeModuleLock(CreateModuleLock(*graph)));
    VerifyModuleLock(lock, *graph);
    graph.reset();
    ir.reset();
    assert(handler.Compile(retained, 8, "dark", &glass.motion) == glass);
    assert(CatalogContentDigest(*catalog) == CatalogContentDigest(*Custom(0, true)));

    auto tiny = ThemeDefinition{};
    DomainReject([&] { handler.Compile(tiny, 0, "dark", &glass.motion); }, false);
    const auto qualified = Alias(source, true);
    Reject(
        [&] { BindModule(GraphOf(Replace(qualified, "f8: \"prism\"", "f8: $motion"), catalog)); },
        ModuleErrorCode::InvalidSemantic);
    Reject(
        [&] {
            BindModule(GraphOf(Replace(qualified, "\"Scheme1\"", "T.InputShape.Bounds"), catalog));
        },
        ModuleErrorCode::InvalidSemantic);
    ModuleBindingLimits limits;
    limits.expressions = 1;
    Reject([&] { BindModule(GraphOf(qualified, catalog), {}, limits); }, ModuleErrorCode::Budget);
}

void Contracts()
{
    for (unsigned invalid = 1; invalid <= 4; ++invalid) {
        CatalogReject([invalid] { Custom(invalid); });
    }
    const auto source = Read();
    for (const auto variation : {5U, 6U}) {
        const auto narrowed = Custom(variation);
        assert(CatalogContentDigest(*narrowed) != CatalogContentDigest(*Custom()));
        DomainReject([&] { tests::PrepareLiteralTheme(Alias(source, false), narrowed); });
    }
    DomainReject([&] {
        tests::PrepareLiteralTheme(
            Replace(source, "Theme(\"glass\"", "Theme(\"glass\", id:\"glass\""));
    });
    DomainReject([&] {
        tests::PrepareLiteralTheme(Replace(source, "tint: \"@windowTint\"", "tint: \"@\""));
    });
    DomainReject([&] {
        tests::PrepareLiteralTheme(Replace(source, "Theme(\"glass\"", "Palette(\"light\""));
    });
    DomainReject([&] {
        tests::PrepareLiteralTheme(Replace(source, "Material(\"window\"", "Material(\"wrong\""));
    });
    DomainReject([&] {
        tests::PrepareLiteralTheme(Replace(source, "Number(\"blur_radius\", value: 16)",
                                           "Number(\"blur_radius\", value: 49)"));
    });
    const auto syntax = ParseSyntax(source, {{9}, "theme-budget.prism"});
    LiteralDomainValues values(StandardDslCatalog());
    DomainBindingLimits limits;
    limits.literal_bytes = 1;
    DomainReject([&] {
        DomainBinder(StandardDslCatalog(), {{9}, "theme-budget.prism"}, limits)
            .Bind(syntax, values);
    });
    const auto references = ParseSyntax(R"(Theme("x", name:"x", motion:"x") {
        Number("x", value:"@longname")
    })",
                                        {{9}, "theme-reference-budget.prism"});
    limits.literal_bytes = 5;
    DomainReject([&] {
        DomainBinder(StandardDslCatalog(), {{9}, "theme-reference-budget.prism"}, limits)
            .Bind(references, values);
    });
}
} // namespace

int main()
{
    SharedHandler();
    Contracts();
}
