#include "fixtures/dsl_module_fixture.hpp"
#include "prism/runtime/dsl_component_preparation.hpp"
#include "prism/runtime/dsl_resource.hpp"
#include <filesystem>
#include <fstream>
#include <unistd.h>
using namespace module_test;

namespace {
template <typename F> void RejectSource(F operation, SourceErrorCode code)
{
    try {
        operation();
    } catch (const SourceError &error) {
        if (error.Code() != code) {
            std::cerr << error.what() << '\n';
        }
        assert(error.Code() == code);
        return;
    }
    assert(false);
}

void Write(const std::filesystem::path &path, std::string_view bytes)
{
    std::ofstream output(path, std::ios::binary);
    output.write(bytes.data(), bytes.size());
    assert(output.good());
}

struct TempRoot {
    std::filesystem::path path =
        std::filesystem::temp_directory_path() / ("prism-resource-" + std::to_string(getpid()));

    TempRoot()
    {
        assert(std::filesystem::create_directory(path));
    }

    ~TempRoot()
    {
        std::filesystem::remove_all(path);
    }
};

void CheckBinaryProviders()
{
    const std::string opaque("\0\xff\x80"
                             "data",
                             7);
    const std::string large(SourceProvider::max_bytes + 1, 'b');
    MemorySourceProvider memory({"binary"}, {{"opaque", opaque}, {"large", large}});
    TempRoot root;
    Write(root.path / "opaque", opaque);
    Write(root.path / "large", large);
    DirectorySourceProvider directory({"binary"}, root.path.string());
    for (const SourceProvider *provider : {static_cast<const SourceProvider *>(&memory),
                                           static_cast<const SourceProvider *>(&directory)}) {
        const auto value = provider->ReadBinary("./opaque", opaque.size());
        assert(value->bytes == opaque && value->digest == DigestContent(opaque));
        assert(value->provider_instance == provider->Instance());
        assert(provider->ReadBinary("large", large.size())->bytes == large);
        RejectSource([&] { provider->Read("opaque"); }, SourceErrorCode::InvalidEncoding);
        RejectSource([&] { provider->Read("large"); }, SourceErrorCode::Budget);
        RejectSource([&] { provider->ReadBinary("opaque", opaque.size() - 1); },
                     SourceErrorCode::Budget);
        RejectSource([&] { provider->ReadBinary("opaque", 0); }, SourceErrorCode::Budget);
        RejectSource([&] { provider->ReadBinary("opaque", SourceProvider::max_binary_bytes + 1); },
                     SourceErrorCode::Budget);
        std::stop_source stop;
        stop.request_stop();
        RejectSource([&] { provider->ReadBinary("opaque", 8, stop.get_token()); },
                     SourceErrorCode::Cancelled);
    }
    std::filesystem::create_symlink("opaque", root.path / "link");
    RejectSource([&] { directory.ReadBinary("link", 8); }, SourceErrorCode::Io);
    assert(memory.Instance() != directory.Instance());
}

void CheckRouting()
{
    auto files = Files();
    files["app/ui/cover.bin"] = "local";
    files["app/other/cover.bin"] = "other file directory";
    files["app/assets/cover.bin"] = "app mount";
    files["widgets/assets/cover.bin"] = std::string("\0\xff", 2);
    auto app = Application();
    app.resources = {{"org.example.notes", "./assets"}};
    ResourceContext context(Index(files), app);
    const auto local = context.Resolve(app.id, "app/ui/Main.prism", "./cover.bin");
    assert(local.path == "app/ui/cover.bin" && local.module == app.id);
    assert(context.Read(app.id, "app/ui/Main.prism", "cover.bin", 32)->reference !=
           context.Read(app.id, "app/other/Section.prism", "cover.bin", 32)->reference);
    assert(context.Resolve(app.id, "app/ui/Main.prism", "res://org.example.notes/cover.bin").path ==
           "app/assets/cover.bin");
    const auto resource =
        context.Read(app.id, "app/ui/Main.prism", "res://org.example.widgets/assets/cover.bin", 16);
    assert(resource->reference.module.value == "org.example.widgets");
    assert(resource->reference.path == "widgets/assets/cover.bin");
    assert(resource->reference.kind == ResourceKind::Binary);
    assert(resource->reference.content == DigestContent(resource->bytes->bytes));
    context.Verify(resource);

    RejectSource([&] { context.Read(app.id, "app/ui/Main.prism", "res://org.example.notes", 16); },
                 SourceErrorCode::Missing);
    for (const auto uri :
         {"res://org.example.notes/", "res://org.example.notes/../outside",
          "res://org.example.notes/a%2fb", "res://org.example.notes/a?b",
          "res://org.example.notes/a#b", "res://org.example.notes/a\\b", "res:///cover",
          "res://bad-authority/x", "../outside", "/outside", "https://example/image"}) {
        RejectSource([&] { context.Resolve(app.id, "app/ui/Main.prism", uri); },
                     SourceErrorCode::InvalidPath);
    }
    RejectSource([&] { context.Resolve(app.id, "application/Main.prism", "cover.bin"); },
                 SourceErrorCode::InvalidPath);
    Reject([&] { context.Resolve(app.id, "app/ui/Main.prism", "res://Missing/a"); },
           ModuleErrorCode::Missing);
    Reject([&] { context.Read(app.id, "app/ui/Main.prism", "res://Missing/a", 16); },
           ModuleErrorCode::Missing);
    app.dependencies = {{"Prism.Controls"}};
    ResourceContext restricted(Index(files), app);
    Reject([&] { restricted.Resolve(app.id, "app/ui/Main.prism", "res://org.example.widgets/a"); },
           ModuleErrorCode::UndeclaredDependency);
    app.resources.push_back({"org.example.widgets", "."});
    Reject([&] { ResourceContext invalid(Index(files), app); }, ModuleErrorCode::Duplicate);
}

void CheckContextIsolationAndLifetime()
{
    ResourceLease old;
    std::weak_ptr<const SourceProvider> provider;
    auto files = Files();
    files["app/ui/cover"] = "same";
    {
        const auto index = Index(files);
        provider = index->Provider(Application().provider);
        ResourceContext context(index, Application());
        old = context.Read(Application().id, "app/ui/Main.prism", "cover", 16);
        assert(context.Read(Application().id, "app/ui/Main.prism", "./cover", 16)->reference ==
               old->reference);
    }
    assert(provider.expired());
    assert(old->bytes->bytes == "same");
    ResourceContext other(Index(files), Application());
    const auto current = other.Read(Application().id, "app/ui/Main.prism", "cover", 16);
    assert(old->bytes->uri == current->bytes->uri);
    assert(old->reference.provider == current->reference.provider);
    assert(old->reference.content == current->reference.content);
    assert(old->reference != current->reference);
    RejectSource([&] { other.Verify(old); }, SourceErrorCode::Changed);
}

void CheckDirectoryChanges()
{
    TempRoot root;
    std::filesystem::create_directory(root.path / "ui");
    Write(root.path / "ui/cover", "old");
    ModuleIndexBuilder builder(StandardDslCatalog());
    builder.AddProvider(std::make_shared<const DirectorySourceProvider>(
        SourceProviderId{"directory"}, root.path.string()));
    ResourceContext context(builder.Freeze(), {{"App"}, {"directory"}, "", {}, {}});
    const auto old = context.Read({"App"}, "ui/Main.prism", "cover", 16);
    for (const auto replacement : {"new", "smaller? actually longer", ""}) {
        Write(root.path / "ui/cover", replacement);
        RejectSource([&] { context.Verify(old); }, SourceErrorCode::Changed);
    }
    assert(old->bytes->bytes == "old");
    std::filesystem::remove(root.path / "ui/cover");
    RejectSource([&] { context.Verify(old); }, SourceErrorCode::Changed);
}

void CheckResourceSourceImports()
{
    auto files = Files();
    files["app/ui/Main.prism"] = R"(import "res://org.example.widgets/ui/Section.prism" as Widgets;
export document Main { Widgets.PublicSection() })";
    files["widgets/ui/Section.prism"] = R"(import Prism.Controls as UI;
export component PublicSection() { UI.Text("From mounted source") })";
    const auto graph = Graph(Index(files));
    const auto entry = graph->Entries()[0].symbol.source;
    const auto symbol = graph->Resolve(entry, {"Widgets.PublicSection", {}});
    assert(symbol.module.value == "org.example.widgets");
    assert(graph->Source(symbol.source)->source->path == "widgets/ui/Section.prism");
    assert(graph->Modules().at(Application().id).dependencies.contains(symbol.module));
    const auto lock = CreateModuleLock(*graph);
    assert(ModuleGraphDigest(*Graph(Index(files))) == ModuleGraphDigest(*graph));
    VerifyModuleLock(DecodeModuleLock(EncodeModuleLock(lock)), *graph);
    auto missing_dependency = lock;
    for (auto &item : missing_dependency.modules) {
        if (item.id == Application().id) {
            item.dependencies.clear();
        }
    }
    Reject([&] { VerifyModuleLock(missing_dependency, *graph); }, ModuleErrorCode::InvalidManifest);
    const auto typed = BindModule(graph);
    const auto prepared =
        PrepareExpandedComponent(ExpandComponent(typed, typed->Entries()[0].declaration));
    assert(prepared.NodeCount() == 1 && prepared.Images().empty());
    const auto blueprint = LinkComponent(prepared);
    assert(blueprint.kind == Kind::Text);
    files["widgets/ui/Section.prism"] += "\nconst Changed: Number = 3;";
    assert(ModuleGraphDigest(*Graph(Index(files))) != ModuleGraphDigest(*graph));

    files = Files();
    files["app/ui/Main.prism"] = R"(import "res://org.example.notes/Local.prism" as Local;
export document Main { Local.Public() })";
    auto app = Application();
    app.resources = {{"org.example.notes", "ui"}};
    const ModuleEntryRequest request{"Master", "ui/Main.prism#Main"};
    const auto own = ResolveModules(Index(files), app, std::span(&request, 1), Context());
    VerifyModuleLock(CreateModuleLock(*own), *own);
    assert(own->Resources()
               ->Resolve(app.id, "app/ui/Main.prism", "res://org.example.notes/Local.prism")
               .path == "app/ui/Local.prism");
    auto tampered = CreateModuleLock(*own);
    for (auto &item : tampered.modules) {
        if (item.id == app.id) {
            assert(!item.resources.empty());
            item.resources.clear();
        }
    }
    Reject([&] { VerifyModuleLock(tampered, *own); }, ModuleErrorCode::InvalidManifest);

    files["app/ui/Main.prism"] = R"(import resource "res://org.example.notes/opaque" as Data;
export document Main { Data() })";
    files["app/ui/opaque"] = std::string("\0\xff", 2);
    const auto data = ResolveModules(Index(files), app, std::span(&request, 1), Context());
    assert(data->DataResources().size() == 1);
    assert(data->DataResources()[0]->bytes->bytes == std::string("\0\xff", 2));
    assert(data->Sources().size() == 1);
}

class CancellingProvider final : public SourceProvider {
public:
    explicit CancellingProvider(std::stop_source &stop)
        : SourceProvider({"cancel"}, "memory://cancel"), stop_(stop)
    {
    }

    std::uint64_t RetainedBytes() const noexcept override
    {
        return sizeof(*this) + IdentityBytes();
    }

private:
    std::stop_source &stop_;

    std::string ReadBytes(const std::string &, std::size_t, std::stop_token) const override
    {
        stop_.request_stop();
        return "discard this result";
    }
};

void CheckCancellationAfterRead()
{
    std::stop_source stop;
    CancellingProvider provider(stop);
    RejectSource([&] { provider.ReadBinary("data", 64, stop.get_token()); },
                 SourceErrorCode::Cancelled);
}

class ChangingMountProvider final : public SourceProvider {
public:
    ChangingMountProvider() : SourceProvider({"mount-change"}, "memory://mount-change")
    {
    }

    std::uint64_t RetainedBytes() const noexcept override
    {
        return sizeof(*this) + IdentityBytes();
    }

private:
    mutable bool changed_{};

    std::string ReadBytes(const std::string &path, std::size_t, std::stop_token) const override
    {
        if (path == "mod/prism.module.json") {
            return changed_
                       ? R"({"id":"Example.Mod","requires":[],"exports":[],"resources":[{"authority":"example.mod","source":"other"}]})"
                       : R"({"id":"Example.Mod","requires":[],"exports":[],"resources":[{"authority":"example.mod","source":"assets"}]})";
        }
        changed_ = true;
        return "old mount bytes";
    }
};

void CheckMountChangeDuringRead()
{
    ModuleIndexBuilder builder(StandardDslCatalog());
    builder.AddProvider(std::make_shared<const ChangingMountProvider>());
    builder.AddSourceModule({"mount-change"}, "mod/prism.module.json");
    ResourceContext context(builder.Freeze(),
                            {{"App"}, {"mount-change"}, "app", {{"Example.Mod"}}, {}});
    RejectSource([&] { context.Read({"App"}, "app/Main.prism", "res://example.mod/cover", 64); },
                 SourceErrorCode::Changed);
}
} // namespace

int main()
{
    CheckBinaryProviders();
    CheckRouting();
    CheckContextIsolationAndLifetime();
    CheckDirectoryChanges();
    CheckResourceSourceImports();
    CheckCancellationAfterRead();
    CheckMountChangeDuringRead();
}
