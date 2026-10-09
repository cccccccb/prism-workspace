#include "fixtures/dsl_module_fixture.hpp"
#include "fixtures/png_bytes.hpp"
#include "prism/runtime/dsl_component_preparation.hpp"
#include "prism/runtime/load_plan.hpp"
#include "prism/runtime/png_codec.hpp"
#include "prism/runtime/task_scheduler.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <poll.h>
#include <thread>

using namespace module_test;
using namespace prism;

namespace {
const std::string Imports = "import Prism.Core as C; import Prism.Controls as U; ";

std::map<std::string, std::string> SourceFiles(std::string body)
{
    auto files = Files();
    files["app/ui/Main.prism"] = Imports + body;
    files["app/ui/cover.png"] = PngBytes();
    return files;
}

ResolvedModuleLease Resolve(std::map<std::string, std::string> files, ModuleGraphLimits limits = {},
                            std::string entry = "ui/Main.prism#Main")
{
    auto app = Application();
    app.dependencies.push_back({"Prism.Core"});
    const ModuleEntryRequest request{"Master", std::move(entry)};
    return ResolveModules(Index(std::move(files)), app, std::span(&request, 1), Context(), {},
                          limits);
}

PreparedComponent Prepare(const ResolvedModuleLease &graph, ComponentPreparationLimits limits = {})
{
    const auto typed = BindModule(graph);
    return PrepareExpandedComponent(ExpandComponent(typed, typed->Entries()[0].declaration), {},
                                    limits);
}

PreparedComponent Prepare(std::string body)
{
    return Prepare(Resolve(SourceFiles(std::move(body))));
}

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

void CheckTypedLifetimeAndLock()
{
    auto files = SourceFiles(R"(import "./parts/Cover.prism" as Parts;
import resource "./cover.png" as Art;
const Local:C.ImageResource=Art;
export document Main { U.HStack { Parts.Cover() Parts.Cover(Local) } })");
    files["app/ui/parts/Cover.prism"] = Imports + R"(
import resource "./cover.png" as Art;
export const Default:C.ImageResource=Art;
export component Cover(image:C.ImageResource=Default) { U.Image($image) })";
    files["app/ui/parts/cover.png"] = PngBytes() + "different resource content";
    auto graph = Resolve(files);
    assert(graph->Sources().size() == 2 && graph->DataResources().size() == 2);
    auto typed = BindModule(graph);
    const auto lock = typed->ContentLock();
    assert(lock.data.size() == 2);
    assert(lock == DecodeModuleLock(EncodeModuleLock(lock)));
    VerifyModuleLock(lock, *graph);
    for (const auto &data : lock.data) {
        assert(data.kind == ResourceKind::Binary && data.media_type == "application/octet-stream");
    }
    assert(std::count_if(lock.imports.begin(), lock.imports.end(), [](const auto &item) {
               return item.kind == SyntaxImportKind::Resource;
           }) == 2);
    auto expanded = ExpandComponent(typed, typed->Entries()[0].declaration);
    auto prepared = PrepareExpandedComponent(expanded);
    std::weak_ptr<const ResolvedModuleGraph> graph_weak = graph;
    std::weak_ptr<const TypedModuleIR> typed_weak = typed;
    expanded.reset();
    typed.reset();
    graph.reset();
    assert(graph_weak.expired() && typed_weak.expired());
    assert(prepared.Images().size() == 2);
    assert(prepared.Images()[0].resource->reference.path == "app/ui/parts/cover.png");
    assert(prepared.Images()[1].resource->reference.path == "app/ui/cover.png");
    assert(prepared.Images()[0].source.source_path == "memory://same/app/ui/parts/Cover.prism");
    assert(prepared.Images()[0].origin.source.value != prepared.Images()[1].origin.source.value);
    assert(prepared.RetainedBytes() > PngBytes().size() * 2);
    assert(prepared.Images()[0].resource->reference.kind == ResourceKind::Image);

    const auto again = Resolve(files);
    assert(CreateModuleLock(*again) == lock);
    const auto second = Prepare(again);
    assert(second.Images()[0].Key() != prepared.Images()[0].Key());
    assert(second.Images()[0].uri == prepared.Images()[0].uri);
    files["app/ui/parts/cover.png"] += "change";
    const auto changed = Resolve(files);
    Reject([&] { VerifyModuleLock(lock, *changed); }, ModuleErrorCode::LockMismatch);
    auto bad = lock;
    bad.data[0].byte_size++;
    Reject([&] { VerifyModuleLock(bad, *again); }, ModuleErrorCode::InvalidManifest);
}

void CheckResourceOnlyClosure()
{
    auto files = SourceFiles(R"(import resource "res://org.example.widgets/cover.png" as Art;
export document Main { U.Image(Art) })");
    files["widgets/cover.png"] = PngBytes();
    files["widgets/ui/Section.prism"] = "this is deliberately invalid DSL";
    const auto data_only = Resolve(files);
    assert(data_only->Sources().size() == 1);
    assert(data_only->Modules().at({"org.example.widgets"}).exports.empty());
    const auto prepared = Prepare(data_only);
    assert(prepared.Images().front().resource->reference.module.value == "org.example.widgets");
    VerifyModuleLock(CreateModuleLock(*data_only), *data_only);

    files["widgets/ui/Section.prism"] = R"(import Prism.Controls as U;
export component PublicSection() { U.Text("Section") })";
    files["app/ui/Main.prism"] = Imports + R"(
import resource "res://org.example.widgets/cover.png" as Art;
import org.example.widgets as W;
export document Main { U.VStack { U.Image(Art) W.Section() } })";
    const auto upgraded = Resolve(files);
    assert(upgraded->Sources().size() == 2);
    assert(upgraded->Modules().at({"org.example.widgets"}).exports.contains("Section"));
    assert(Prepare(upgraded).Images().size() == 1);
    VerifyModuleLock(CreateModuleLock(*upgraded), *upgraded);
}

void CheckContractRejectionsAndBudgets()
{
    for (const auto &body :
         {R"(export document Main { U.Image("./cover.png") })",
          R"(import resource "./cover.png" as Art; export document Main { U.Text(Art) })",
          R"(import resource "./cover.png" as Art; const Raw:C.Resource=Art;
export document Main { U.Image(Raw) })",
          R"(export document Main(image:C.ImageResource) { U.Image($image) })",
          R"(import resource "./cover.png" as Art;
export document Main { U.Image(Art).state(when:"hovered",source:Art) })"}) {
        Invalid([&] { Prepare(body); });
    }
    auto files = SourceFiles(R"(import resource "./cover.png" as Art;
export document Main { U.Image(Art) })");
    files["app/ui/cover.png"] = "not PNG";
    Reject([&] { Prepare(Resolve(files)); }, ModuleErrorCode::InvalidSemantic);

    files["app/ui/cover.png"] = PngBytes();
    ModuleGraphLimits limits;
    limits.resource_entry_bytes = PngBytes().size() - 1;
    Reject([&] { Resolve(files, limits); }, ModuleErrorCode::Budget);
    limits.resource_entry_bytes = 16 * 1024 * 1024;
    limits.resource_bytes = PngBytes().size() - 1;
    Reject([&] { Resolve(files, limits); }, ModuleErrorCode::Budget);
    limits.resource_bytes = PngBytes().size() * 2;
    limits.resources = 1;
    files["app/ui/other.png"] = PngBytes();
    files["app/ui/Main.prism"] = Imports + R"(import resource "./cover.png" as One;
import resource "./other.png" as Two;
export document Main { U.HStack { U.Image(One) U.Image(Two) } })";
    Reject([&] { Resolve(files, limits); }, ModuleErrorCode::Budget);

    const auto graph = Resolve(files);
    const auto prepared = Prepare(graph);
    ComponentPreparationLimits preparation;
    preparation.retained_bytes = prepared.RetainedBytes() - 1;
    Invalid([&] { Prepare(graph, preparation); });
    auto resource = prepared.Images().front().resource;
    assert(!MatchesResource(resource, {ResourceKind::Binary, {"application/octet-stream"}, 1024}));
    assert(!MatchesResource(resource, {ResourceKind::Image, {"image/png"}, 1}));
    assert(!ValidResourceContract({ResourceKind::Image, {"image/jpeg"}, 1024}));
    assert(!ValidResourceContract({ResourceKind::Image, {"image/png", "image/png"}, 1024}));
    assert(!DecodePngBytes(PngBytes(), 1));
    assert(!DecodePngBytes(PngBytes().substr(0, 33), 64 * 1024 * 1024));
}

struct Resolver {
    std::vector<ResourceRef> *seen;

    contracts::ResourceId operator()(const PreparedImage &image) const
    {
        assert(image.resource && image.resource->bytes->bytes == PngBytes());
        seen->push_back(image.resource->reference);
        return {seen->size()};
    }
};

void CheckCompositionAndDiagnostics()
{
    const std::string body = R"(import resource "./cover.png" as Art;
export document Main { U.Image(Art) })";
    auto one = SourceFiles(body);
    auto two = SourceFiles(body);
    one["app/ui/Main.prism"].replace(one["app/ui/Main.prism"].find("document Main"), 13,
                                     "document One");
    two["app/ui/Main.prism"].replace(two["app/ui/Main.prism"].find("document Main"), 13,
                                     "document Two");
    const auto first = Prepare(Resolve(one, {}, "ui/Main.prism#One"));
    const auto second = Prepare(Resolve(two, {}, "ui/Main.prism#Two"));
    const auto plan = CompileLoadPlan(R"(Interface(layout:"layout.prism") {
        Component(id:"One",source:"one.prism",phase:"critical")
        Component(id:"Two",source:"two.prism",phase:"critical")
    })",
                                      {}, "/package");
    const auto layout =
        PrepareLayout(R"(HStack { Slot(component:"One") Slot(component:"Two") })", plan);
    const std::vector<PreparedUnit> units{{"One", first}, {"Two", second}};
    const auto composed = ComposeCritical(plan, layout, units);
    assert(composed.Images().size() == 2);
    std::vector<ResourceRef> seen;
    LinkComponent(composed, Resolver{&seen});
    assert(seen.size() == 2 && seen[0] != seen[1]);
    try {
        LinkComponent(composed);
        assert(false);
    } catch (const LoadFailure &error) {
        assert(error.Diagnostic().stage == LoadStage::ResourceLink);
        assert(error.Diagnostic().span == first.Images()[0].origin);
        assert(error.Diagnostic().source.source_path == "memory://same/app/ui/Main.prism");
    }
}

struct Codec {
    std::thread::id owner;
    std::atomic<unsigned> *worker_calls;

    std::optional<ImageDescription> Inspect(std::string_view bytes) const
    {
        assert(std::this_thread::get_id() != owner);
        ++*worker_calls;
        return InspectPngBytes(bytes);
    }

    std::optional<DecodedImage> Decode(std::string_view bytes, std::size_t limit) const
    {
        assert(std::this_thread::get_id() != owner);
        ++*worker_calls;
        return DecodePngBytes(bytes, limit);
    }
};

void Finish(ImageResources &images, contracts::ResourceId id)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (images.State(id) == ImageState::Loading && std::chrono::steady_clock::now() < deadline) {
        pollfd fd{images.CompletionFd(), POLLIN, 0};
        assert(poll(&fd, 1, 100) >= 0);
        images.Poll();
    }
    assert(images.State(id) != ImageState::Loading);
}

void CheckAsyncOwner()
{
    const std::string body = R"(import resource "./cover.png" as Art;
export document Main { U.Image(Art) })";
    auto prepared = Prepare(body);
    std::atomic<unsigned> calls{};
    Codec codec{std::this_thread::get_id(), &calls};
    ImageResources owner(InspectPng, DecodePngBounded, {}, 128 * 1024 * 1024,
                         std::bind_front(&Codec::Inspect, codec),
                         std::bind_front(&Codec::Decode, codec));
    const auto resource = prepared.Images()[0].resource;
    const auto id = owner.Request(resource);
    assert(id && owner.Request(resource) == id);
    const auto generation = owner.Generation(id);
    const auto independent = Prepare(body);
    const auto other = owner.Request(independent.Images()[0].resource);
    assert(other && other != id);
    Finish(owner, id);
    Finish(owner, other);
    assert(owner.State(id) == ImageState::Ready && calls == 4);
    const auto expected = DecodePngBytes(PngBytes(), 64 * 1024 * 1024);
    assert(expected && owner.Get(id)->rgba == expected->rgba);
    const auto retained = owner.Retain(id);
    owner.Release(id);
    assert(owner.Get(id) == nullptr && retained->rgba == expected->rgba);
    const auto replacement = owner.Request(resource);
    assert(replacement != id && owner.Generation(replacement) != generation);
    owner.Release(replacement);

    ImageResources tiny(InspectPng, DecodePngBounded, {}, PngBytes().size() - 1, InspectPngBytes,
                        DecodePngBytes);
    assert(!tiny.Request(resource));

    auto files = SourceFiles(body);
    files["app/ui/cover.png"] = PngBytes().substr(0, 33);
    const auto incomplete = Prepare(Resolve(files));
    const auto failed = owner.Request(incomplete.Images()[0].resource);
    assert(failed);
    Finish(owner, failed);
    assert(owner.State(failed) == ImageState::Failed && !owner.Get(failed));
}
} // namespace

int main()
{
    CheckTypedLifetimeAndLock();
    CheckResourceOnlyClosure();
    CheckContractRejectionsAndBudgets();
    CheckCompositionAndDiagnostics();
    CheckAsyncOwner();
    std::cout << "Typed resource import, composition and asynchronous PNG owner passed\n";
}
