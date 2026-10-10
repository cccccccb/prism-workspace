#include "fixtures/dsl_module_fixture.hpp"
using namespace module_test;

namespace {
void CheckResolution()
{
    const auto graph = Graph();
    assert(graph->Sources().size() == 3 && graph->Modules().size() == 4);
    const auto file = graph->Entries()[0].symbol.source;
    const auto *unit = graph->Source(file);
    const auto &main = std::get<SyntaxDocumentExport>(unit->document.declarations[2]);
    const auto section = graph->Resolve(file, {main.root.name, main.root.name_span});
    assert(section.kind == ModuleSymbolKind::Component &&
           section.module.value == "org.example.widgets");
    assert(graph->Source(section.source)->source->path == "widgets/ui/Section.prism");
    const auto type = graph->Resolve(file, {"UI.Text", {}});
    assert(type.kind == ModuleSymbolKind::NativeType);
    assert(graph->Index()->Catalog()->FindType(type.native_type)->name == "Text");
    assert(graph->Resolve(file, {"Local.Public", {}}).kind == ModuleSymbolKind::Component);
    assert(graph->Resolve(file, {"Private", {}}).kind == ModuleSymbolKind::Constant);
    assert(graph->Resolve(file, {"title", {}}, DeclarationId{2}).kind ==
           ModuleSymbolKind::Parameter);
    assert(graph->Resolve(file, {"Widgets", {}}).kind == ModuleSymbolKind::Namespace);
    Reject([&] { graph->Resolve(file, {"Local.Hidden", main.root.name_span}); },
           ModuleErrorCode::NotExported);
    Reject([&] { graph->Resolve(file, {"Local.UI", {}}); }, ModuleErrorCode::UnknownSymbol);
    Reject([&] { graph->Resolve(file, {"Widgets.PrivateSection", {}}); },
           ModuleErrorCode::UnknownSymbol);
    Reject([&] { graph->Resolve(file, {"title", {}}); }, ModuleErrorCode::UnknownSymbol);
    Reject([&] { graph->Resolve(file, {"Text", {}}); }, ModuleErrorCode::UnknownSymbol);
    const auto preview = Graph(Index(), "Preview.prism");
    assert(preview->Sources().size() == 1 && preview->Modules().size() == 1);
    auto altered = Files();
    altered["app/ui/Main.prism"] = "broken master syntax";
    assert(Graph(Index(altered), "Preview.prism")->Sources().size() == 1);
    Reject([] { Graph(Index(), "ui/Main.prism"); }, ModuleErrorCode::InvalidEntry);
    Reject([] { Graph(Index(), "ui/Main.prism#Private"); }, ModuleErrorCode::NotExported);
    Reject([] { Graph(Index(), "ui/Main.prism#Reusable"); }, ModuleErrorCode::NotExported);
}

void CheckFailures()
{
    auto files = Files();
    files["app/ui/Main.prism"] = "import Unknown.Module as X; export document Main { X.Test() }";
    try {
        Graph(Index(files));
        assert(false);
    } catch (const ModuleError &error) {
        assert(error.Code() == ModuleErrorCode::UndeclaredDependency);
        assert(error.Span().source.value == 1 && error.Span().begin.column == 8);
        assert(error.Origin().uri == "memory://same/app/ui/Main.prism");
    }
    files = Files();
    files["app/ui/Main.prism"] =
        "import \"./Local.prism\" as X; export document Main { X.Public() }";
    files["app/ui/Local.prism"] =
        "import \"./Main.prism\" as Y; export component Public() { Y.Main() }";
    Reject([&] { Graph(Index(files)); }, ModuleErrorCode::Cycle);
    files = Files();
    files["app/ui/Main.prism"] = "import Prism.Controls as UI; component C(UI: String) { "
                                 "UI.Text($UI) } export document Main { C() }";
    Reject([&] { Graph(Index(files)); }, ModuleErrorCode::Shadowing);
    files["app/ui/Main.prism"] =
        "import Prism.Controls as UI; const UI: Number = 1; export document Main { UI.Text() }";
    try {
        Graph(Index(files));
        assert(false);
    } catch (const prism::compiler::CompilerError &error) {
        assert(error.Message().find("duplicate declaration or import alias") != std::string::npos);
    }
    files["app/ui/Main.prism"] =
        "import \"res://notes/main.prism\" as X; export document Main { X.View() }";
    Reject([&] { Graph(Index(files)); }, ModuleErrorCode::Missing);
    files["app/ui/Main.prism"] =
        "import \"../escape.prism\" as X; export document Main { X.View() }";
    Reject([&] { Graph(Index(files)); }, ModuleErrorCode::InvalidSource);
    files = Files();
    files["widgets/ui/Section.prism"] = "component PublicSection() { Anything() }";
    Reject([&] { Graph(Index(files)); }, ModuleErrorCode::NotExported);
    files["widgets/ui/Section.prism"] = "export document PublicSection { Anything() }";
    Reject([&] { Graph(Index(files)); }, ModuleErrorCode::InvalidManifest);
    const auto index = Index();
    const ModuleEntryRequest request{"Master", "ui/Main.prism#Main"};
    auto app = Application();
    app.dependencies.clear();
    Reject([&] { ResolveModules(index, app, std::span(&request, 1), Context()); },
           ModuleErrorCode::UndeclaredDependency);
    ModuleGraphLimits limits;
    limits.files = 1;
    Reject(
        [&] {
            ResolveModules(index, Application(), std::span(&request, 1), Context(), {}, limits);
        },
        ModuleErrorCode::Budget);
    limits = {};
    limits.bytes = 10;
    Reject(
        [&] {
            ResolveModules(index, Application(), std::span(&request, 1), Context(), {}, limits);
        },
        ModuleErrorCode::Budget);
    limits = {};
    limits.imports = 1;
    Reject(
        [&] {
            ResolveModules(index, Application(), std::span(&request, 1), Context(), {}, limits);
        },
        ModuleErrorCode::Budget);
    limits = {};
    limits.depth = 0;
    Reject(
        [&] {
            ResolveModules(index, Application(), std::span(&request, 1), Context(), {}, limits);
        },
        ModuleErrorCode::Budget);
    std::stop_source cancelled;
    cancelled.request_stop();
    try {
        ResolveModules(index, Application(), std::span(&request, 1), Context(),
                       cancelled.get_token());
        assert(false);
    } catch (const SourceError &error) {
        assert(error.Code() == SourceErrorCode::Cancelled);
    }
}

void CheckIndexAndIsolation()
{
    ModuleIndexBuilder builder(StandardDslCatalog());
    const auto a = std::make_shared<const MemorySourceProvider>(SourceProviderId{"a"}, Files(),
                                                                "memory://same");
    builder.AddProvider(a);
    Reject([&] { builder.AddProvider(a); }, ModuleErrorCode::Duplicate);
    builder.AddSourceModule({"a"}, "widgets/prism.module.json");
    Reject([&] { builder.AddSourceModule({"a"}, "widgets/prism.module.json"); },
           ModuleErrorCode::Duplicate);
    const auto first = builder.Freeze();
    auto files = Files();
    files["app/Preview.prism"] = "Other()";
    builder.AddProvider(std::make_shared<const MemorySourceProvider>(SourceProviderId{"b"}, files,
                                                                     "memory://same"));
    const auto second = builder.Freeze();
    Reject([&] { first->Provider({"b"}); }, ModuleErrorCode::Missing);
    const ModuleEntryRequest entry{"Preview", "Preview.prism"};
    const auto g1 = ResolveModules(second, Application({"a"}), std::span(&entry, 1), Context());
    const auto g2 = ResolveModules(second, Application({"b"}), std::span(&entry, 1), Context());
    assert(g1->Sources()[0].source->uri == g2->Sources()[0].source->uri);
    assert(ModuleGraphDigest(*g1) != ModuleGraphDigest(*g2));
    files = Files();
    files["widgets/prism.module.json"] =
        R"({"id":"Prism.Controls","requires":[],"exports":[],"resources":[]})";
    Reject([&] { Index(files); }, ModuleErrorCode::Duplicate);
    files["widgets/prism.module.json"] =
        R"({"id":"org.example.widgets","requires":[{"module":"Absent"}],"exports":[],"resources":[]})";
    Reject([&] { Index(files); }, ModuleErrorCode::Missing);
    files["widgets/prism.module.json"] =
        R"({"id":"org.example.widgets","requires":[{"module":"org.example.widgets"}],"exports":[],"resources":[]})";
    Reject([&] { Index(files); }, ModuleErrorCode::Cycle);
}

void CheckSharedUriWithinGraph()
{
    std::map<std::string, std::string> files{
        {"Main.prism",
         "import Example.A as A; import Example.B as B; export document Main { A.C() }"},
        {"mods/a.json",
         R"({"id":"Example.A","requires":[{"module":"Prism.Controls"}],"exports":[{"name":"C","kind":"component","source":"Common.prism","symbol":"C"}],"resources":[]})"},
        {"mods/b.json",
         R"({"id":"Example.B","requires":[{"module":"Prism.Controls"}],"exports":[{"name":"C","kind":"component","source":"Common.prism","symbol":"C"}],"resources":[]})"},
        {"mods/Common.prism",
         "import Prism.Controls as UI; export component C() { UI.Text(\"same\") }"}};
    ModuleIndexBuilder builder(StandardDslCatalog());
    builder.AddProvider(
        std::make_shared<const MemorySourceProvider>(SourceProviderId{"shared"}, files));
    builder.AddSourceModule({"shared"}, "mods/a.json");
    builder.AddSourceModule({"shared"}, "mods/b.json");
    const ModuleEntryRequest entry{"Main", "Main.prism#Main"};
    const auto graph =
        ResolveModules(builder.Freeze(), {{"App"}, {"shared"}, "", {{"Example.A"}, {"Example.B"}}},
                       std::span(&entry, 1), Context());
    const auto caller = graph->Entries()[0].symbol.source;
    const auto a = graph->Resolve(caller, {"A.C", {}});
    const auto b = graph->Resolve(caller, {"B.C", {}});
    assert(a.module != b.module && a.source != b.source);
    assert(graph->Source(a.source)->source->uri == graph->Source(b.source)->source->uri);
    VerifyModuleLock(DecodeModuleLock(EncodeModuleLock(CreateModuleLock(*graph))), *graph);

    files = Files();
    files["other.json"] =
        R"({"id":"Other","requires":[],"exports":[],"resources":[{"authority":"org.example.widgets","source":"."}]})";
    ModuleIndexBuilder mounts(StandardDslCatalog());
    mounts.AddProvider(
        std::make_shared<const MemorySourceProvider>(SourceProviderId{"mounts"}, files));
    mounts.AddSourceModule({"mounts"}, "widgets/prism.module.json");
    mounts.AddSourceModule({"mounts"}, "other.json");
    Reject([&] { mounts.Freeze(); }, ModuleErrorCode::Duplicate);
}

class OversizedProvider final : public SourceProvider {
public:
    OversizedProvider() : SourceProvider({"large"}, "memory://large")
    {
    }

    std::uint64_t RetainedBytes() const noexcept override
    {
        return sizeof(*this) + IdentityBytes();
    }

private:
    std::string ReadBytes(const std::string &path, std::size_t, std::stop_token) const override
    {
        return path == "Main.prism" ? "import \"./big\" as X; export document Main { X.View() }"
                                    : std::string(max_bytes + 1, 'x');
    }
};

void CheckImportedSourceBudget()
{
    ModuleIndexBuilder builder(StandardDslCatalog());
    builder.AddProvider(std::make_shared<const OversizedProvider>());
    const ModuleEntryRequest entry{"Main", "Main.prism#Main"};
    Reject(
        [&] {
            ResolveModules(builder.Freeze(), {{"App"}, {"large"}, "", {}}, std::span(&entry, 1),
                           Context());
        },
        ModuleErrorCode::Budget);
}

class ChangingProvider final : public SourceProvider {
public:
    ChangingProvider() : SourceProvider({"changing"}, "memory://changing")
    {
    }

    std::uint64_t RetainedBytes() const noexcept override
    {
        return sizeof(*this) + IdentityBytes();
    }

private:
    mutable unsigned reads_{};

    std::string ReadBytes(const std::string &, std::size_t, std::stop_token) const override
    {
        return ++reads_ == 1 ? "First()" : "Second()";
    }
};

void CheckChangedSource()
{
    ModuleIndexBuilder builder(StandardDslCatalog());
    builder.AddProvider(std::make_shared<const ChangingProvider>());
    const ModuleEntryRequest entry{"Preview", "Preview.prism"};
    try {
        ResolveModules(builder.Freeze(), {{"Example"}, {"changing"}, "", {}}, std::span(&entry, 1),
                       Context());
        assert(false);
    } catch (const SourceError &error) {
        assert(error.Code() == SourceErrorCode::Changed);
    }
}
} // namespace

int main()
{
    CheckResolution();
    CheckFailures();
    CheckIndexAndIsolation();
    CheckChangedSource();
    CheckSharedUriWithinGraph();
    CheckImportedSourceBudget();
}
