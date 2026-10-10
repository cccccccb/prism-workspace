#include "fixtures/dsl_module_fixture.hpp"
#include "fixtures/png_bytes.hpp"
#include "prism/runtime/dsl_component_preparation.hpp"
#include "resource_pack_p.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;
using namespace module_test;
using namespace prism::runtime;

namespace {
template <typename F> void Invalid(F operation)
{
    try {
        operation();
    } catch (const std::exception &error) {
        assert(*error.what());
        return;
    }
    assert(false);
}

struct Root {
    std::filesystem::path path = std::filesystem::temp_directory_path() /
                                 ("prism-resource-pack-" + std::to_string(getpid()));

    Root()
    {
        assert(std::filesystem::create_directory(path));
    }

    ~Root()
    {
        std::filesystem::remove_all(path);
    }
};

void Write(const std::filesystem::path &path, std::string_view bytes)
{
    std::ofstream output(path, std::ios::binary);
    output.write(bytes.data(), bytes.size());
    assert(output.good());
}

std::string Read(const std::filesystem::path &path)
{
    std::ifstream input(path, std::ios::binary);
    assert(input);
    return {std::istreambuf_iterator<char>(input), {}};
}

std::vector<ResourcePackInput> Inputs()
{
    return {{"app/Main.prism", SourceEntryKind::Text, "text/x-prism", R"(
import Prism.Controls as U;
import "res://org.example.widgets" as W;
import resource "res://org.example.widgets/cover.png" as Cover;
export document Main { U.HStack { W.Public() U.Image(Cover) } })"},
            {"widgets/prism.module.json", SourceEntryKind::Text, "application/json",
             R"({"id":"org.example.widgets","requires":[{"module":"Prism.Controls"}],
"exports":[{"name":"Section","kind":"component","source":"ui/Section.prism","symbol":"Public"}],
"resources":[{"authority":"org.example.widgets","source":"ui"}]})"},
            {"widgets/ui/Section.prism", SourceEntryKind::Text, "text/x-prism",
             R"(import Prism.Controls as U; export component Public() { U.Text("Packed") })"},
            {"widgets/ui/cover.png", SourceEntryKind::Image, "image/png", PngBytes()},
            {"opaque.bin", SourceEntryKind::Binary, "application/octet-stream",
             std::string("\0\xff", 2)}};
}

std::string Pack()
{
    return BuildResourcePack(Inputs(), {{"widgets/ui", "widgets/ui/Section.prism"}});
}

ResolvedModuleLease Resolve(std::shared_ptr<const ResourcePackProvider> provider)
{
    ModuleIndexBuilder builder(StandardDslCatalog());
    builder.AddProvider(provider);
    builder.AddSourceModule(provider->Id(), "widgets/prism.module.json");
    const ModuleEntryRequest entry{"Master", "Main.prism#Main"};
    return ResolveModules(
        builder.Freeze(),
        {{"App"}, provider->Id(), "app", {{"Prism.Controls"}, {"org.example.widgets"}}},
        std::span(&entry, 1), Context());
}

PreparedComponent Prepare(const ResolvedModuleLease &graph)
{
    const auto typed = BindModule(graph);
    return PrepareExpandedComponent(ExpandComponent(typed, typed->Entries()[0].declaration));
}

void CheckRoundTripAndModule()
{
    auto bytes = Pack();
    auto provider = ResourcePackProvider::Embed({"packed"}, bytes);
    provider->VerifyAll();
    assert(provider->Size() == bytes.size() && provider->Index().entries.size() == 5);
    assert(provider->DirectoryEntry("widgets/ui") == "widgets/ui/Section.prism");
    assert(!provider->DirectoryEntry("app"));
    assert(provider->ReadBinary("opaque.bin", 2)->bytes == std::string("\0\xff", 2));
    assert(provider->Read("app/Main.prism")->metadata.kind == SourceEntryKind::Text);
    Invalid([&] { provider->Read("opaque.bin"); });
    Invalid([&] { provider->Read("widgets/ui/cover.png"); });
    Invalid([&] { provider->ReadBinary("opaque.bin", 1); });
    Invalid([&] { provider->Read("missing"); });
    auto graph = Resolve(provider);
    auto prepared = Prepare(graph);
    assert(prepared.Images().size() == 1 && prepared.NodeCount() == 3);
    const auto resource = prepared.Images()[0].resource;
    assert(resource->bytes->bytes == PngBytes());
    assert(resource->reference.container == provider->ContainerDigest());
    const auto lock = CreateModuleLock(*graph);
    assert(lock == DecodeModuleLock(EncodeModuleLock(lock)));
    assert(lock.data[0].metadata.kind == SourceEntryKind::Image);
    assert(lock.data[0].metadata.container == provider->ContainerDigest());
    std::weak_ptr<const ResourcePackProvider> weak = provider;
    graph.reset();
    provider.reset();
    bytes.assign(bytes.size(), 'x');
    assert(weak.expired() && resource->bytes->bytes == PngBytes());

    auto equivalent = ResourcePackProvider::Embed({"packed"}, Pack());
    VerifyModuleLock(lock, *Resolve(equivalent));
    assert(Prepare(Resolve(equivalent)).Images()[0].Key() != prepared.Images()[0].Key());
    auto inputs = Inputs();
    inputs.back().bytes += "\n// changes container provenance";
    auto changed = ResourcePackProvider::Embed(
        {"packed"}, BuildResourcePack(inputs, {{"widgets/ui", "widgets/ui/Section.prism"}}));
    const auto changed_graph = Resolve(changed);
    Reject([&] { VerifyModuleLock(lock, *changed_graph); }, ModuleErrorCode::LockMismatch);
    assert(Prepare(changed_graph).Images()[0].resource->reference.content ==
           resource->reference.content);

    inputs = Inputs();
    inputs[3].kind = SourceEntryKind::Binary;
    inputs[3].media_type = "application/octet-stream";
    auto wrong = ResourcePackProvider::Embed(
        {"packed"}, BuildResourcePack(inputs, {{"widgets/ui", "widgets/ui/Section.prism"}}));
    Reject([&] { Prepare(Resolve(wrong)); }, ModuleErrorCode::InvalidSemantic);
}

std::string Wrap(std::string index, std::string payload)
{
    return pack_detail::EncodeHeader({index.size(),
                                      pack_detail::header_bytes + index.size() + payload.size(),
                                      DigestContent(index)}) +
           index + payload;
}

template <typename F> std::string Mutate(F mutate)
{
    const auto original = Pack();
    const auto header = pack_detail::DecodeHeader(std::string_view(original).substr(0, 56));
    auto index =
        pack_detail::DecodeIndex(std::string_view(original).substr(56, header.index_bytes));
    mutate(index);
    return Wrap(pack_detail::EncodeIndex(index), original.substr(56 + header.index_bytes));
}

void CheckMalformedPacks()
{
    const auto open = [](std::string bytes) {
        ResourcePackProvider::Embed({"bad"}, bytes);
    };
    auto bytes = Pack();
    bytes[0] = 'X';
    Invalid([&] { open(bytes); });
    bytes = Pack();
    bytes[24] ^= 1;
    Invalid([&] { open(bytes); });
    Invalid([&] { open(Pack().substr(0, 55)); });
    Invalid([&] { open(Pack() + "extra"); });
    Invalid([&] { open(Wrap(R"({"entries":[],"entries":[],"directories":[]})", "")); });
    Invalid([&] { open(Wrap(R"({"entries":[],"directories":[],"unknown":0})", "")); });
    Invalid([&] { open(Mutate([](auto &i) { i.entries[1].offset = UINT64_MAX; })); });
    Invalid([&] { open(Mutate([](auto &i) { i.entries[1].offset = 0; })); });
    Invalid([&] { open(Mutate([](auto &i) { i.entries[1].size = UINT64_MAX; })); });
    Invalid([&] { open(Mutate([](auto &i) { i.entries[1].path = i.entries[0].path; })); });
    Invalid([&] { open(Mutate([](auto &i) { std::swap(i.entries[0], i.entries[1]); })); });
    Invalid([&] { open(Mutate([](auto &i) { i.entries[0].path = "../escape"; })); });
    Invalid([&] { open(Mutate([](auto &i) { i.entries[0].path = "./not-canonical"; })); });
    Invalid([&] { open(Mutate([](auto &i) { i.entries[0].path = "a%2fb"; })); });
    Invalid([&] { open(Mutate([](auto &i) { i.entries[0].media_type = "image/png"; })); });
    Invalid([&] { open(Mutate([](auto &i) { i.directories[0].entry = "app/Main.prism"; })); });
    Invalid([&] { open(Mutate([](auto &i) { i.directories[0].entry = "missing"; })); });
    Invalid([&] { open(Mutate([](auto &i) { i.directories.push_back(i.directories[0]); })); });
    Invalid([&] {
        BuildResourcePack({{"a", SourceEntryKind::Binary, "application/octet-stream", ""},
                           {"a/b", SourceEntryKind::Binary, "application/octet-stream", ""}});
    });
    Invalid([&] {
        BuildResourcePack({{"a", SourceEntryKind::Text, "text/x-prism", std::string("\0", 1)}});
    });
    Invalid([&] { BuildResourcePack({{"a", SourceEntryKind::Image, "image/jpeg", "bad"}}); });
    // The index is valid; unused payload corruption is found on read or VerifyAll.
    bytes = Pack();
    bytes.back() ^= 1;
    const auto corrupt = ResourcePackProvider::Embed({"bad"}, bytes);
    assert(corrupt->ReadBinary("opaque.bin", 2)->bytes == std::string("\0\xff", 2));
    Invalid([&] { corrupt->VerifyAll(); });
    Invalid([&] { corrupt->ReadBinary("widgets/ui/cover.png", 1024); });

    ResourcePackLimits limits;
    limits.entries = 1;
    Invalid([&] { ResourcePackProvider::Embed({"limited"}, Pack(), {}, limits); });
    limits = {};
    limits.index_bytes = 1;
    Invalid([&] { ResourcePackProvider::Embed({"limited"}, Pack(), {}, limits); });
    limits = {};
    limits.pack_bytes = Pack().size() - 1;
    Invalid([&] { ResourcePackProvider::Embed({"limited"}, Pack(), {}, limits); });
    limits = {};
    limits.index_bytes = 0;
    Invalid([&] { BuildResourcePack(Inputs(), {}, {}, limits); });
    std::stop_source stop;
    stop.request_stop();
    Invalid([&] { ResourcePackProvider::Embed({"cancelled"}, Pack(), stop.get_token()); });
    const auto provider = ResourcePackProvider::Embed({"cancel"}, Pack());
    Invalid([&] { provider->Read("app/Main.prism", stop.get_token()); });
    Invalid([&] { provider->VerifyAll(stop.get_token()); });
}

void CheckFileSnapshots()
{
    Root root;
    const auto path = root.path / "source.prismres";
    Write(path, Pack());
    auto file = ResourcePackProvider::OpenFile({"file"}, path.string());
    file->VerifyAll();
    auto embedded = ResourcePackProvider::Embed({"file"}, Pack());
    assert(CreateModuleLock(*Resolve(file)) == CreateModuleLock(*Resolve(embedded)));
    const auto retained = file->ReadBinary("widgets/ui/cover.png", 1024);
    Write(path, Pack() + "changed");
    Invalid([&] { file->Read("app/Main.prism"); });
    assert(retained->bytes == PngBytes());
    Write(path, Pack());
    file = ResourcePackProvider::OpenFile({"file"}, path.string());
    std::filesystem::rename(path, root.path / "moved.prismres");
    Write(path, Pack());
    Invalid([&] { file->Read("app/Main.prism"); });
    std::filesystem::create_symlink(path, root.path / "link");
    Invalid([&] { ResourcePackProvider::OpenFile({"link"}, (root.path / "link").string()); });
    assert(mkfifo((root.path / "fifo").c_str(), 0600) == 0);
    Invalid([&] { ResourcePackProvider::OpenFile({"fifo"}, (root.path / "fifo").string()); });
    Invalid([&] { ResourcePackProvider::OpenFile({"relative"}, "relative.prismres"); });
}

int Run(const std::string &tool, std::vector<std::string> arguments)
{
    arguments.insert(arguments.begin(), tool);
    std::vector<char *> argv;
    for (auto &argument : arguments) {
        argv.push_back(argument.data());
    }
    argv.push_back(nullptr);
    pid_t pid{};
    assert(posix_spawn(&pid, tool.c_str(), nullptr, nullptr, argv.data(), environ) == 0);
    int status{};
    assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status));
    return WEXITSTATUS(status);
}

void CheckTool(const std::string &tool)
{
    Root root;
    ResourcePackSpec spec;
    for (const auto &input : Inputs()) {
        const auto target = root.path / input.path;
        std::filesystem::create_directories(target.parent_path());
        Write(target, input.bytes);
        spec.files.push_back({input.path, input.path, input.kind, input.media_type});
    }
    spec.directories = {{"widgets/ui", "widgets/ui/Section.prism"}};
    const auto spec_path = root.path / "spec.json";
    const auto output = root.path / "output.prismres";
    Write(spec_path, EncodeResourcePackSpec(spec));
    assert(EncodeResourcePackSpec(DecodeResourcePackSpec(Read(spec_path))) ==
           EncodeResourcePackSpec(spec));
    assert(Run(tool, {"build", root.path.string(), spec_path.string(), output.string()}) == 0);
    assert(Read(output) == Pack());
    assert(Run(tool, {"verify", output.string()}) == 0);
    assert(Run(tool, {"build", root.path.string(), spec_path.string(), output.string()}) == 1);
    assert(Read(output) == Pack());
    Write(output, Pack() + "corrupt");
    assert(Run(tool, {"verify", output.string()}) == 1);
    Write(spec_path, R"({"files":[],"files":[],"directories":[]})");
    const auto rejected = root.path / "rejected.prismres";
    assert(Run(tool, {"build", root.path.string(), spec_path.string(), rejected.string()}) == 1);
    assert(!std::filesystem::exists(rejected));
    for (const auto &entry : std::filesystem::directory_iterator(root.path)) {
        assert(entry.path().filename().string().find(".tmp-") == std::string::npos);
    }
}
} // namespace

int main(int argc, char **argv)
{
    assert(argc == 2);
    CheckRoundTripAndModule();
    CheckMalformedPacks();
    CheckFileSnapshots();
    CheckTool(argv[1]);
    std::cout << "Resource pack/embedded module, bounds, content identity and tool tests passed\n";
}
