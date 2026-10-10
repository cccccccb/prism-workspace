#include "fixtures/domain_author.hpp"
#include "fixtures/dsl_module_fixture.hpp"
#include "fixtures/resource_root.hpp"
#include "prism/runtime/dsl_typed_module.hpp"
#include "prism/theme/motion_compiler.hpp"
#include <algorithm>
#include <array>
#include <fstream>
#include <iterator>
#include <string>

using namespace module_test;
using namespace prism;

namespace {
const ModuleId custom{"Test.Motion"};
const std::array names{"Suite", "Curve", "Route", "Task", "Hidden", "Owner", "Projection"};

std::string Field(DomainFieldRole role)
{
    return "a" + std::to_string(static_cast<unsigned>(role));
}

std::string Read()
{
    std::ifstream input(tests::ResourceRoot() / "motions/prism/motion.prism");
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
    builder.AddModule({custom, {{"Prism.Core"}, {"Prism.Motion"}}});
    auto easing = *StandardDslCatalog()->FindValueType({{"Prism.Motion"}, {8}});
    easing.key.module = custom;
    easing.name = "Mode";
    for (auto &member : easing.members) {
        member.value = "curve" + std::to_string(*member.semantic_code);
    }
    if (invalid == 1) {
        easing.members.front().semantic_code = 4;
    } else if (invalid == 2) {
        easing.members.front().semantic_code.reset();
    } else if (invalid == 3) {
        easing.members.back().value = easing.members.front().value;
    }
    builder.AddValueType(easing);
    for (const auto &native : StandardDslCatalog()->Domains()) {
        if (native.key.module != ModuleId{"Prism.Motion"}) {
            continue;
        }
        auto descriptor = native;
        descriptor.key.module = custom;
        descriptor.name = names[descriptor.key.symbol.value - 1];
        for (auto &field : descriptor.fields) {
            field.name = Field(field.role);
            if (field.value_type) {
                field.value_type->module = custom;
            }
            if (field.role == DomainFieldRole::DurationMs) {
                if (invalid == 4) {
                    field.contract.max_value = 10001;
                } else if (invalid == 5) {
                    field.contract.sources |= SourceBit(ValueSource::Theme);
                } else if (invalid == 11) {
                    field.contract.max_value = 200;
                }
            }
            if (invalid == 6 && field.role == DomainFieldRole::Easing) {
                field.value_type.reset();
            }
            if (invalid == 7 && descriptor.strategy == DomainStrategy::MotionPanelHidden &&
                field.role == DomainFieldRole::Opacity) {
                field.contract.max_value = 1;
            }
        }
        if (invalid == 8 && descriptor.root) {
            descriptor.positional.clear();
        } else if (invalid == 9 && descriptor.strategy == DomainStrategy::MotionTaskPresentation) {
            descriptor.children.push_back(DomainStrategy::MotionTiming);
        } else if (invalid == 10 && descriptor.strategy == DomainStrategy::MotionTiming) {
            descriptor.name = "Mode";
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
        if (descriptor.key.module != ModuleId{"Prism.Motion"}) {
            continue;
        }
        source = All(source, descriptor.name,
                     (qualified ? "M." : "") + std::string(names[descriptor.key.symbol.value - 1]));
        for (const auto &field : descriptor.fields) {
            fields[field.name] = Field(field.role);
        }
    }
    for (const auto &[name, alias] : fields) {
        source = All(source, name + ":", alias + ":");
    }
    const auto *easing = StandardDslCatalog()->FindValueType({{"Prism.Motion"}, {8}});
    for (const auto &member : easing->members) {
        source = All(source, "\"" + std::get<std::string>(member.value) + "\"",
                     "\"curve" + std::to_string(*member.semantic_code) + "\"");
    }
    return source;
}

ResolvedModuleLease GraphOf(std::string source, CatalogLease catalog,
                            std::string declaration = "export document Main")
{
    ModuleIndexBuilder index(catalog);
    index.AddProvider(std::make_shared<const MemorySourceProvider>(
        SourceProviderId{"motion"},
        std::map<std::string, std::string>{
            {"Main.prism",
             "import Test.Motion as M; import Prism.Core as Core; import Prism.Loading as Load; "
             "import \"./Values.prism\" as V; " +
                 declaration + " {" + source + "}"},
            {"Values.prism", "import Prism.Core as Core; export const Duration: Core.Number = 240; "
                             "export const Timing: Core.String = \"spatial\";"}}));
    const ModuleEntryRequest entry{"Motion", "Main.prism#Main"};
    return ResolveModules(index.Freeze(),
                          {{"App"}, {"motion"}, "", {custom, {"Prism.Core"}, {"Prism.Loading"}}},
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

void SharedLowering()
{
    const auto source = Read();
    const auto catalog = Custom();
    const auto motion = theme::LoadMotion(tests::ResourceRoot() / "motions", "prism");
    auto prepared = tests::PrepareLiteralMotion(Alias(source, false), catalog);
    const auto authored = theme::PrepareMotion(
        "import Test.Motion as M; export document Default {" + Alias(source, true) + "}", catalog);
    assert(authored.Root()->key.module == custom && authored.Value() == motion);
    assert(prepared.Root()->key.module == custom && prepared.Value() == motion);
    auto module_source = Alias(source, true);
    module_source = Replace(module_source, Field(DomainFieldRole::DurationMs) + ": 240",
                            Field(DomainFieldRole::DurationMs) + ": V.Duration");
    module_source = Replace(module_source, Field(DomainFieldRole::Timing) + ": \"spatial\"",
                            Field(DomainFieldRole::Timing) + ": V.Timing");
    module_source = Replace(module_source, "\"curve2\"", "M.Mode.EaseOutCubic");
    auto graph = GraphOf(module_source, catalog);
    auto ir = BindModule(graph);
    const auto *main = ir->Declaration(ir->Entries()[0].declaration);
    assert(main && main->domain && main->motion && !main->root && !main->theme && !main->loading);
    assert(main->motion->Value() == motion);
    auto retained = *main->motion;
    auto lock = DecodeModuleLock(EncodeModuleLock(CreateModuleLock(*graph)));
    VerifyModuleLock(lock, *graph);
    graph.reset();
    ir.reset();
    assert(retained.Value() == motion);
    assert(MotionDomainHandler({}).Lower(retained.Root(), catalog).Value() == motion);
    assert(CatalogContentDigest(*catalog) == CatalogContentDigest(*Custom(0, true)));
    assert(CatalogContentDigest(*catalog) != CatalogContentDigest(*Custom(11)));
    DomainReject([&] { tests::PrepareLiteralMotion(Alias(source, false), Custom(11)); });

    const auto foreign = Replace(module_source, "M.Mode.EaseOutCubic", "Load.Phase.Critical");
    Reject([&] { BindModule(GraphOf(foreign, catalog)); }, ModuleErrorCode::InvalidSemantic);
    const auto dynamic = Replace(module_source, "V.Duration", "$duration");
    Reject([&] { BindModule(GraphOf(dynamic, catalog)); }, ModuleErrorCode::InvalidSemantic);
    const auto reference = Replace(module_source, "V.Duration", "\"@duration\"");
    Reject([&] { BindModule(GraphOf(reference, catalog)); }, ModuleErrorCode::InvalidSemantic);
    Reject(
        [&] {
            BindModule(
                GraphOf(module_source, catalog, "export document Main(duration: Core.Number)"));
        },
        ModuleErrorCode::InvalidSemantic);
    ModuleBindingLimits limits;
    limits.expressions = 1;
    Reject([&] { BindModule(GraphOf(module_source, catalog), {}, limits); },
           ModuleErrorCode::Budget);
    std::stop_source stop;
    stop.request_stop();
    try {
        BindModule(GraphOf(module_source, catalog), stop.get_token());
        assert(false);
    } catch (const SourceError &error) {
        assert(error.Code() == SourceErrorCode::Cancelled);
    }
}

void Contracts()
{
    for (unsigned invalid = 1; invalid <= 10; ++invalid) {
        CatalogReject([invalid] { Custom(invalid); });
    }
    const auto source = Read();
    for (const auto &attempt :
         {Replace(source, "MotionSet(\"prism\")", "MotionSet(\"prism\", id:\"prism\")"),
          Replace(source, "MotionSet(\"prism\")", "MotionSet(\"invalid.id\")"),
          Replace(source, "Timing(\"spatial\"", "Timing(\"invalid name\""),
          Replace(source, "timing: \"spatial\"", "timing: \"missing\""),
          Replace(source, "durationMs: 240", "durationMs: 0.5"),
          Replace(source, "durationMs: 240", "durationMs: \"@duration\""),
          Replace(source, "TaskPresentation {",
                  "TaskPresentation { Timing(\"x\",durationMs:0,easing:\"linear\")"),
          Replace(source, "PanelHidden", "OwnerOpen"),
          Replace(source, "PanelProjection(rotateX: 16, distance: 900)", ""),
          Replace(source, "PanelProjection(rotateX: 16, distance: 900)",
                  "PanelProjection(rotateX: 46, distance: 900)"),
          Replace(source, "PanelHidden(translateX: 0", "PanelHidden(translateX: 513"),
          Replace(source, "TaskPresentation {",
                  "TaskPresentation { "
                  "OwnerOpen(translateX:0,translateY:0,scale:1,originX:0.5,originY:0.5,opacity:1)"),
          Replace(source, "Timing(\"spatial\", durationMs: 240",
                  "Timing(\"spatial\", durationMs: 10001")}) {
        DomainReject([&] { tests::PrepareLiteralMotion(attempt); });
    }
    for (unsigned version = 1; version <= 3; ++version) {
        DomainReject([&] {
            tests::PrepareLiteralMotion(
                Replace(source, "MotionSet(\"prism\")",
                        "MotionSet(\"prism\", version:" + std::to_string(version) + ")"));
        });
    }
    auto duplicate = source;
    duplicate.insert(duplicate.rfind('}'), "Timing(\"spatial\",durationMs:0,easing:\"linear\")");
    DomainReject([&] { tests::PrepareLiteralMotion(duplicate); });
    duplicate = source;
    duplicate.insert(duplicate.rfind('}'), "Transition(\"group.geometry\",timing:\"spatial\")");
    DomainReject([&] { tests::PrepareLiteralMotion(duplicate); });
    auto second = source;
    const auto task_at = source.find("TaskPresentation");
    const auto task_end = source.find('}', task_at);
    assert(task_at != source.npos && task_end != source.npos);
    second.insert(second.rfind('}'), source.substr(task_at, task_end - task_at + 1));
    DomainReject([&] { tests::PrepareLiteralMotion(second); });
    try {
        tests::PrepareLiteralMotion(Replace(source, "durationMs: 240", "durationMs: 0.5"), {},
                                    {{9}, "motion-diagnostics.prism"});
        assert(false);
    } catch (const DomainBindingError &error) {
        assert(error.Origin().uri == "motion-diagnostics.prism");
        assert(error.Span().source.value == 9 && error.Span().begin.line > 1);
        assert(error.Message().find("integer") != error.Message().npos);
    }
    auto empty =
        std::string("MotionSet(\"test\") { Timing(\"unused\",durationMs:0,easing:\"linear\") }");
    DomainReject([&] { tests::PrepareLiteralMotion(empty); });
    const auto syntax = ParseSyntax(source, {{9}, "motion-budget.prism"});
    LiteralDomainValues values(StandardDslCatalog());
    DomainBindingLimits limits;
    limits.nodes = 1;
    DomainReject([&] {
        DomainBinder(StandardDslCatalog(), {{9}, "motion-budget.prism"}, limits)
            .Bind(syntax, values);
    });
    limits = {};
    limits.values = 1;
    DomainReject([&] {
        DomainBinder(StandardDslCatalog(), {{9}, "motion-budget.prism"}, limits)
            .Bind(syntax, values);
    });
    limits = {};
    limits.literal_bytes = 1;
    DomainReject([&] {
        DomainBinder(StandardDslCatalog(), {{9}, "motion-budget.prism"}, limits)
            .Bind(syntax, values);
    });
}

void Capacity()
{
    std::string source = "MotionSet(\"capacity\") {";
    for (unsigned i = 0; i < 64; ++i) {
        source += "Transition(\"route" + std::to_string(i) + "\",timing:\"later\") ";
    }
    source += "Timing(\"later\",durationMs:10000,easing:\"linear\") ";
    for (unsigned i = 0; i < 63; ++i) {
        source += "Timing(\"unused" + std::to_string(i) + "\",durationMs:0,easing:\"linear\") ";
    }
    source += "}";
    assert(
        theme::CompileMotion(tests::DomainDocument(source, {"Prism.Motion"})).transitions.size() ==
        64);
    DomainReject([&] {
        tests::PrepareLiteralMotion(Replace(source, "Timing(\"unused0\",durationMs:0",
                                            "Timing(\"unused0\",durationMs:0.5"));
    });
    DomainReject([&] {
        tests::PrepareLiteralMotion(
            Replace(source, "}", "Timing(\"overflow\",durationMs:0,easing:\"linear\") }"));
    });
    std::string timings = "MotionSet(\"timings\") { Transition(\"x\",timing:\"t0\") ";
    for (unsigned i = 0; i < 65; ++i) {
        timings += "Timing(\"t" + std::to_string(i) + "\",durationMs:0,easing:\"linear\") ";
    }
    timings += "}";
    DomainReject([&] { tests::PrepareLiteralMotion(timings); });
    std::string routes = "MotionSet(\"routes\") { Timing(\"base\",durationMs:0,easing:\"linear\") ";
    for (unsigned i = 0; i < 65; ++i) {
        routes += "Transition(\"r" + std::to_string(i) + "\",timing:\"base\") ";
    }
    routes += "}";
    DomainReject([&] { tests::PrepareLiteralMotion(routes); });
}
} // namespace

int main()
{
    SharedLowering();
    Contracts();
    Capacity();
}
