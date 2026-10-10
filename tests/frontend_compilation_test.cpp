#include "fixtures/dsl_module_fixture.hpp"
#include "fixtures/png_bytes.hpp"
#include "fixtures/resource_root.hpp"
#include "prism/compiler/lexer.hpp"
#include "prism/runtime/frontend_compilation.hpp"
#include "prism/runtime/resource_pack.hpp"
#include <filesystem>
#include <fstream>
#include <future>
#include <set>
#include <unistd.h>

using namespace module_test;
using namespace prism::runtime;
namespace compiler = prism::compiler;

namespace {
std::map<std::string, std::string> FrontendFiles()
{
    auto files = module_test::Files();
    files["app/ui/Main.prism"] = R"(import Prism.Controls as UI;
import org.example.widgets as Widgets; import "./Local.prism" as Local;
export document Main { Widgets.Section() }
export document Other { Local.Public() })";
    files["widgets/ui/Section.prism"] = R"(import Prism.Controls as UI;
export component PublicSection() { UI.Text("Notes") })";
    files["app/ui/Local.prism"] = R"(import Prism.Controls as UI;
export component Public() { UI.Text("Local") })";
    return files;
}

ModuleIndexLease FrontendIndex(std::map<std::string, std::string> files = FrontendFiles())
{
    return module_test::Index(std::move(files));
}

FrontendRequest Request(std::string path = "ui/Main.prism#Main",
                        FrontendKind kind = FrontendKind::View)
{
    return {Application(), {"Selected", std::move(path)}, kind, {"Text", "Raster"}, {}};
}

void CheckViewAndLock()
{
    const auto index = FrontendIndex();
    const auto candidate = PrepareFrontend(index, Request());
    assert(candidate.Kind() == FrontendKind::View);
    const auto &view = std::get<PreparedComponent>(candidate.Payload());
    assert(view.NodeCount() == 1 && view.Source().component_id == "Main");
    assert(candidate.Source().source_path == "memory://same/app/ui/Main.prism");
    assert(candidate.ContentLock().compiler == FrontendImplementationDigest());
    assert(FrontendImplementationDigest() != Context().compiler_digest);
    assert(candidate.Digest() == DigestContent(EncodeModuleLock(candidate.ContentLock())));
    std::size_t expected_bytes{};
    for (const auto &[path, bytes] : FrontendFiles()) {
        if (path != "app/Preview.prism") {
            expected_bytes += bytes.size();
        }
    }
    assert(candidate.SourceBytes() == expected_bytes);
    assert(candidate.RetainedBytes() > candidate.SourceBytes() + view.RetainedBytes());
    assert(index->RetainedBytes() > candidate.SourceBytes());
    candidate.VerifySources(index);
    auto request = Request();
    request.expected_lock = candidate.ContentLock();
    const auto equivalent = PrepareFrontend(FrontendIndex(), request);
    assert(equivalent.ContentLock() == candidate.ContentLock());
    Reject([&] { candidate.VerifySources(FrontendIndex()); }, ModuleErrorCode::SourceChanged);
    Reject([&] { candidate.VerifySources({}); }, ModuleErrorCode::SourceChanged);
    request.expected_lock->compiler = DigestContent("test-only wrong compiler");
    Reject([&] { PrepareFrontend(index, request); }, ModuleErrorCode::LockMismatch);
    request = Request();
    request.capabilities.push_back("Text");
    Reject([&] { PrepareFrontend(index, request); }, ModuleErrorCode::InvalidManifest);
    for (const auto kind : {FrontendKind::Loading, FrontendKind::Theme, FrontendKind::Motion}) {
        Reject([&] { PrepareFrontend(index, Request("ui/Main.prism#Main", kind)); },
               ModuleErrorCode::InvalidEntry);
    }
}

void CheckPreviewIsolationAndLifetime()
{
    auto files = FrontendFiles();
    const std::string preview =
        "import Prism.Controls as U; export document Preview { U.Text(\"Preview\") }";
    files["app/Preview.prism"] = preview;
    files["app/ui/Main.prism"] = "Broken {";
    files["widgets/ui/Section.prism"] = "AlsoBroken {";
    auto provider =
        std::make_shared<const MemorySourceProvider>(SourceProviderId{"context-a"}, files);
    std::weak_ptr<const SourceProvider> weak = provider;
    auto index = [&] {
        ModuleIndexBuilder builder(StandardDslCatalog());
        builder.AddProvider(provider);
        builder.AddSourceModule(provider->Id(), "widgets/prism.module.json");
        return builder.Freeze();
    }();
    const auto request = Request("Preview.prism#Preview");
    const auto candidate = PrepareFrontend(index, request);
    assert(candidate.SourceBytes() == preview.size());
    assert(candidate.ContentLock().sources.size() == 1);
    assert(candidate.ContentLock().sources[0].path == "app/Preview.prism");
    assert(candidate.ContentLock().entries.size() == 1);
    assert(candidate.ContentLock().entries[0].role == "Selected");
    candidate.VerifySources(index);
    auto first = std::async(std::launch::async, PrepareFrontend, index, request, std::stop_token{},
                            FrontendCompilationLimits{});
    auto second = std::async(std::launch::async, PrepareFrontend, index, request, std::stop_token{},
                             FrontendCompilationLimits{});
    assert(first.get().ContentLock() == second.get().ContentLock());
    index.reset();
    provider.reset();
    assert(weak.expired());
    const auto blueprint = LinkComponent(std::get<PreparedComponent>(candidate.Payload()));
    assert(blueprint.kind == Kind::Text);
    const auto text = std::find_if(blueprint.properties.begin(), blueprint.properties.end(),
                                   [](const auto &p) { return p.id == DslProperty::Text; });
    assert(text != blueprint.properties.end() && std::get<std::string>(text->value) == "Preview");
}

void CheckShorthandAndLimits()
{
    auto files = FrontendFiles();
    files["app/Short.prism"] = "import Prism.Controls as U; U.Text(\"Short\")";
    const auto short_view = PrepareFrontend(FrontendIndex(files), Request("Short.prism"));
    assert(std::get<PreparedComponent>(short_view.Payload()).NodeCount() == 1);
    const auto index = FrontendIndex();
    FrontendCompilationLimits limits;
    limits.snapshot_bytes = 1;
    Reject([&] { PrepareFrontend(index, Request(), {}, limits); }, ModuleErrorCode::Budget);
    limits = {};
    limits.snapshot_bytes = 33 * 1024 * 1024;
    Reject([&] { PrepareFrontend(index, Request(), {}, limits); }, ModuleErrorCode::Budget);
    limits = {};
    limits.graph.files = 1;
    Reject([&] { PrepareFrontend(index, Request(), {}, limits); }, ModuleErrorCode::Budget);
    limits = {};
    limits.binding.declarations = 1;
    Reject([&] { PrepareFrontend(index, Request(), {}, limits); }, ModuleErrorCode::Budget);
    files["app/Large.prism"] =
        "import Prism.Controls as U; export document Main { U.VStack { U.Text(\"x\") } }";
    const auto large = FrontendIndex(files);
    limits = {};
    limits.expansion.nodes = 1;
    Reject([&] { PrepareFrontend(large, Request("Large.prism#Main"), {}, limits); },
           ModuleErrorCode::Budget);
    limits = {};
    limits.preparation.nodes = 1;
    try {
        PrepareFrontend(large, Request("Large.prism#Main"), {}, limits);
        assert(false);
    } catch (const LoadFailure &error) {
        assert(error.Diagnostic().source.source_path.ends_with("app/Large.prism"));
    }
    std::stop_source stop;
    stop.request_stop();
    const auto candidate = PrepareFrontend(index, Request());
    try {
        candidate.VerifySources(index, stop.get_token());
        assert(false);
    } catch (const SourceError &error) {
        assert(error.Code() == SourceErrorCode::Cancelled);
    }
    try {
        PrepareFrontend(index, Request(), stop.get_token());
        assert(false);
    } catch (const SourceError &error) {
        assert(error.Code() == SourceErrorCode::Cancelled);
    }
}

std::string Read(const std::filesystem::path &path)
{
    std::ifstream input(path, std::ios::binary);
    assert(input);
    return {std::istreambuf_iterator<char>(input), {}};
}

std::string DomainDocument(std::string source, const ModuleId &module)
{
    std::set<std::string> names;
    for (const auto &domain : StandardDslCatalog()->Domains()) {
        if (domain.key.module == module) {
            names.insert(domain.name);
        }
    }
    const auto tokens = compiler::Lexer(source, true).Tokenize();
    for (std::size_t i = tokens.size(); i-- > 1;) {
        const auto &token = tokens[i - 1];
        if (token.type == compiler::TokenType::Identifier && names.contains(token.text) &&
            (tokens[i].type == compiler::TokenType::OpenParen ||
             tokens[i].type == compiler::TokenType::OpenBrace)) {
            source.insert(token.span.begin.offset, "D.");
        }
    }
    return "import " + module.value + " as D; export document Main {" + source + "}";
}

void CheckDomains()
{
    const auto root = prism::tests::ResourceRoot();
    const std::map<std::string, std::string> files{
        {"Loading.prism", R"(import Prism.Loading as L;
export document Main { L.Interface(layout:"not-loaded.prism") {
 L.Component(id:"First",source:"not-loaded-either.prism",phase:L.Phase.Critical)
 L.Component(id:"Later",source:"later.prism",phase:L.Phase.Deferred,after:["First"])
} })"},
        {"Theme.prism", DomainDocument(Read(root / "themes/glass/theme.prism"), {"Prism.Theme"})},
        {"Motion.prism",
         DomainDocument(Read(root / "motions/prism/motion.prism"), {"Prism.Motion"})}};
    ModuleIndexBuilder builder(StandardDslCatalog());
    builder.AddProvider(
        std::make_shared<const MemorySourceProvider>(SourceProviderId{"domains"}, files));
    const auto index = builder.Freeze();
    FrontendRequest request;
    request.application = {
        {"App"}, {"domains"}, "", {{"Prism.Loading"}, {"Prism.Theme"}, {"Prism.Motion"}}};
    request.entry = {"Loading", "Loading.prism#Main"};
    request.kind = FrontendKind::Loading;
    const auto loading = PrepareFrontend(index, request);
    const auto &definition = std::get<LoadDefinition>(loading.Payload());
    assert(loading.RetainedBytes() > loading.SourceBytes());
    assert(definition.components.size() == 2 && definition.layout_path == "not-loaded.prism");
    assert(definition.components[1].phase == LoadPhase::Deferred);
    assert(loading.ContentLock().sources.size() == 1);
    request.entry = {"Motion", "Motion.prism#Main"};
    request.kind = FrontendKind::Motion;
    const auto motion = PrepareFrontend(index, request);
    assert(std::get<MotionDefinition>(motion.Payload()).RetainedBytes() > sizeof(MotionDefinition));
    assert(motion.RetainedBytes() > motion.SourceBytes());
    assert(std::get<MotionDefinition>(motion.Payload()).Value().id == "prism");
    request.entry = {"Theme", "Theme.prism#Main"};
    request.kind = FrontendKind::Theme;
    const auto theme = PrepareFrontend(index, request);
    const auto &appearance = std::get<ThemeDefinition>(theme.Payload());
    assert(appearance.RetainedBytes() > sizeof(ThemeDefinition));
    assert(theme.RetainedBytes() > theme.SourceBytes());
    assert(appearance.Id() == "glass" && appearance.MotionId() == "prism");
    const auto snapshot = ThemeDomainHandler({}).Compile(
        appearance, 5, "dark", &std::get<MotionDefinition>(motion.Payload()).Value());
    assert(snapshot.generation == 5);
    request.kind = FrontendKind::View;
    Reject([&] { PrepareFrontend(index, request); }, ModuleErrorCode::InvalidEntry);
}

void Write(const std::filesystem::path &path, std::string_view bytes)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary);
    output.write(bytes.data(), bytes.size());
    assert(output.good());
}

struct Root {
    std::filesystem::path path =
        std::filesystem::temp_directory_path() / ("prism-frontend-" + std::to_string(getpid()));

    Root()
    {
        assert(std::filesystem::create_directory(path));
    }

    ~Root()
    {
        std::filesystem::remove_all(path);
    }
};

void CheckSourceRevalidation()
{
    Root root;
    const std::map<std::string, std::string> files{
        {"Main.prism", R"(import Prism.Controls as U;
import "./Local.prism" as L; import resource "./cover.png" as Cover;
export document Main { U.VStack { L.Local() U.Image(Cover) } })"},
        {"Local.prism", "import Prism.Controls as U; export component Local() { U.Text(\"x\") }"},
        {"cover.png", PngBytes()}};
    for (const auto &[path, bytes] : files) {
        Write(root.path / path, bytes);
    }
    ModuleIndexBuilder builder(StandardDslCatalog());
    builder.AddProvider(std::make_shared<const DirectorySourceProvider>(SourceProviderId{"dir"},
                                                                        root.path.string()));
    const auto index = builder.Freeze();
    FrontendRequest request;
    request.application = {{"App"}, {"dir"}, "", {{"Prism.Controls"}}};
    request.entry = {"Master", "Main.prism#Main"};
    const auto candidate = PrepareFrontend(index, request);
    candidate.VerifySources(index);
    for (const auto &path : {"Main.prism", "Local.prism", "cover.png"}) {
        Write(root.path / path, files.at(path) + "changed");
        try {
            candidate.VerifySources(index);
            assert(false);
        } catch (const ModuleError &error) {
            assert(error.Code() == ModuleErrorCode::SourceChanged);
            assert(error.Origin().uri.ends_with(path));
        }
        Write(root.path / path, files.at(path));
        candidate.VerifySources(index);
    }
    std::filesystem::remove(root.path / "Local.prism");
    Reject([&] { candidate.VerifySources(index); }, ModuleErrorCode::SourceChanged);
    assert(std::get<PreparedComponent>(candidate.Payload()).Images()[0].resource->bytes->bytes ==
           PngBytes());
}

void CheckPackedSource()
{
    std::vector<ResourcePackInput> inputs{
        {"app/Main.prism", SourceEntryKind::Text, "text/x-prism",
         R"(import Prism.Controls as U; import resource "./cover.png" as Cover;
export document Main { U.Image(Cover) })"},
        {"app/cover.png", SourceEntryKind::Image, "image/png", PngBytes()}};
    auto provider = ResourcePackProvider::Embed({"packed"}, BuildResourcePack(inputs));
    std::weak_ptr<const SourceProvider> weak = provider;
    auto index = [&] {
        ModuleIndexBuilder builder(StandardDslCatalog());
        builder.AddProvider(provider);
        return builder.Freeze();
    }();
    FrontendRequest request;
    request.application = {{"App"}, {"packed"}, "app", {{"Prism.Controls"}}};
    request.entry = {"Master", "Main.prism#Main"};
    const auto candidate = PrepareFrontend(index, request);
    candidate.VerifySources(index);
    assert(candidate.ContentLock().data[0].metadata.container == provider->ContainerDigest());
    index.reset();
    provider.reset();
    assert(weak.expired());
    const auto &view = std::get<PreparedComponent>(candidate.Payload());
    assert(view.Images()[0].resource->bytes->bytes == PngBytes());
}
} // namespace

int main()
{
    CheckViewAndLock();
    CheckPreviewIsolationAndLifetime();
    CheckShorthandAndLimits();
    CheckDomains();
    CheckSourceRevalidation();
    CheckPackedSource();
    std::cout << "Frontend identity " << DigestHex(FrontendImplementationDigest()) << '\n';
    std::cout << "Unified frontend candidates, independent closures, locks and publication checks "
                 "passed\n";
}
