#include "prism/runtime/frontend_composition.hpp"
#include "prism/runtime/scene.hpp"
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <poll.h>
#include <thread>
#include <unistd.h>

using namespace prism::runtime;
using namespace std::chrono_literals;

namespace {
constexpr std::uint64_t mib = 1024 * 1024;
const std::string plan_text = R"(import Prism.Loading as L;
export document Start { L.Interface(layout:"Layout.prism#Frame") {
 L.Binding(name:"title",type:"string",initial:"Ready")
 L.Component(id:"first",source:"First.prism#Article",phase:"critical")
 L.Component(id:"second",source:"Second.prism#Article",phase:"critical",after:["first"])
 L.Component(id:"later",source:"Absent.prism#Article",phase:"deferred",after:["second"])
} })";
const std::string layout_text = R"(import Prism.Controls as U; import Prism.Core as C;
component Mount(id:C.String) { U.Slot(component:$id,flex:1) { U.Text("Loading") } }
export document Frame(title:C.String) { U.VStack {
 U.Text($title)
 U.HStack { Mount("first") Mount("second") Mount("later") }
} })";
const std::string first_text = R"(import Prism.Controls as U; import Prism.Core as C;
export document Article(title:C.String) { U.Text($title) })";
const std::string second_text = R"(import Prism.Controls as U;
export document Article { U.Text("SECOND") })";

ShapedText Shape(std::string_view text, double size)
{
    ShapedText result;
    result.width = text.size() * size * 0.5;
    result.height = size;
    return result;
}

struct Root {
    std::filesystem::path path;

    Root()
    {
        auto pattern =
            (std::filesystem::temp_directory_path() / "prism-composition-XXXXXX").string();
        assert(mkdtemp(pattern.data()));
        path = pattern;
    }

    ~Root()
    {
        std::filesystem::remove_all(path);
    }
};

void Write(const Root &root, std::string_view file, std::string_view text)
{
    std::ofstream out(root.path / file, std::ios::binary);
    out.write(text.data(), text.size());
    assert(out.good());
}

FrontendTaskRequest Request(const Root &root, std::string path, FrontendKind kind,
                            CatalogLease catalog = StandardDslCatalog())
{
    FrontendTaskRequest result;
    result.id = 1;
    result.catalog = std::move(catalog);
    result.sources.providers.push_back(FrontendDirectorySource{{"app"}, root.path.string()});
    result.frontend.application = {
        {"App"}, {"app"}, "", {{"Prism.Controls"}, {"Prism.Core"}, {"Prism.Loading"}}};
    result.frontend.entry = {"Entry", std::move(path)};
    result.frontend.kind = kind;
    return result;
}

TaskCompletion Take(TaskChannel &channel)
{
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    for (;;) {
        if (auto completion = channel.TakeCompletion()) {
            return std::move(*completion);
        }
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now());
        assert(remaining > 0ms);
        pollfd fd{channel.Fd(), POLLIN, 0};
        assert(poll(&fd, 1, remaining.count()) == 1);
    }
}

TaskCompletion Run(TaskChannel &channel, TaskRequest request)
{
    assert(channel.Submit(std::move(request)) == TaskSubmitResult::Accepted);
    return Take(channel);
}

std::shared_ptr<const FrontendTaskOutput> Prepare(TaskChannel &channel, FrontendTaskRequest request)
{
    auto completion = Run(channel, MakeFrontendTask(std::move(request)));
    assert(!completion.error);
    auto prepared = std::dynamic_pointer_cast<const FrontendTaskOutput>(completion.output);
    assert(prepared);
    return prepared;
}

std::shared_ptr<const FrontendTaskOutput> Publish(TaskChannel &channel, FrontendTaskRequest request)
{
    auto prepared = Prepare(channel, std::move(request));
    if (prepared->Diagnostic()) {
        std::cerr << prepared->Diagnostic()->message << '\n';
    }
    assert(prepared->Candidate() && !prepared->Diagnostic());
    auto completion = Run(channel, MakeFrontendPublicationTask(2, std::move(prepared)));
    assert(!completion.error);
    auto result = std::dynamic_pointer_cast<const FrontendTaskOutput>(completion.output);
    assert(result && result->IsPublished() && !result->Diagnostic());
    return result;
}

std::shared_ptr<const FrontendCompositionOutput> Compose(TaskChannel &channel,
                                                         FrontendCompositionRequest request)
{
    auto completion = Run(channel, MakeFrontendCompositionTask(std::move(request)));
    if (completion.error) {
        std::cerr << completion.error->message << '\n';
    }
    assert(!completion.error);
    auto result = std::dynamic_pointer_cast<const FrontendCompositionOutput>(completion.output);
    assert(result);
    return result;
}

template <typename F> void Invalid(F operation)
{
    try {
        operation();
        assert(false);
    } catch (const std::invalid_argument &) {
    }
}

struct Fixture {
    Root root;
    std::shared_ptr<SessionTaskBudget> budget = SessionTaskBudget::Create();
    TaskScheduler scheduler{budget};
    std::shared_ptr<TaskChannel> channel = scheduler.OpenChannel(2, 1, false);

    Fixture()
    {
        Write(root, "Start.prism", plan_text);
        Write(root, "Layout.prism", layout_text);
        Write(root, "First.prism", first_text);
        Write(root, "Second.prism", second_text);
    }

    FrontendCompositionRequest Inputs()
    {
        return {3,
                Publish(*channel, Request(root, "Start.prism#Start", FrontendKind::Loading)),
                Publish(*channel, Request(root, "Layout.prism#Frame", FrontendKind::Layout)),
                {{"second",
                  Publish(*channel, Request(root, "Second.prism#Article", FrontendKind::View))},
                 {"first",
                  Publish(*channel, Request(root, "First.prism#Article", FrontendKind::View))}},
                root.path};
    }
};

void CheckCompositionAndRetention()
{
    Fixture f;
    auto input = f.Inputs();
    const auto &layout = std::get<PreparedLayout>(input.layout->Candidate()->Payload());
    assert(layout.Slots().size() == 3);
    assert(layout.Slots()[0].node_path == std::vector<std::size_t>({1, 0}));
    assert(layout.Slots()[1].node_path == std::vector<std::size_t>({1, 1}));
    assert(layout.Slots()[2].node_path == std::vector<std::size_t>({1, 2}));
    assert(input.layout->Candidate()->DslSourceBytes() == layout_text.size());
    assert(input.layout->Candidate()->RetainedBytes() > layout.RetainedBytes());
    const auto candidate = *input.layout->Candidate();
    std::weak_ptr<const FrontendTaskOutput> weak_layout = input.layout;
    std::weak_ptr<const FrontendTaskOutput> weak_unit = input.critical[0].view;
    auto result = Compose(*f.channel, input);
    if (result->Diagnostic()) {
        std::cerr << result->Diagnostic()->message << '\n';
    }
    assert(!result->Diagnostic());
    assert(!result->Plan().legacy && result->Plan().version == 2);
    assert(result->Plan().package_root == f.root.path && result->Plan().components.size() == 3);
    auto view = result->View();
    const auto &row = view.Root().children[1];
    assert(row.children[0].region == "first" && row.children[0].region_mounted);
    assert(row.children[1].region == "second" && row.children[1].region_mounted);
    assert(row.children[2].region == "later" && !row.children[2].region_mounted);
    assert(std::get<std::string>(row.children[2].children[0].properties[0].value) == "Loading");
    assert(row.children[0].children[0].origin && row.children[0].children[0].component_trace);
    assert(view.Catalog() == layout.Body().Catalog());
    assert(view.SourceBytes() ==
           plan_text.size() + layout_text.size() + first_text.size() + second_text.size());

    Scene scene(LinkComponent(view), Shape, {}, {}, {{"title", std::string("Ready")}});
    assert(scene.AcceptsBinding("title", std::string("Next")));
    assert(!scene.AcceptsBinding("title", 10.0));
    std::reverse(input.critical.begin(), input.critical.end());
    auto reversed = Compose(*f.channel, input);
    assert(!reversed->Diagnostic());
    assert(reversed->View().Root().children[1].children[0].region == "first");
    reversed.reset();
    for (const auto file : {"Start.prism", "Layout.prism", "First.prism", "Second.prism"}) {
        std::filesystem::remove(f.root.path / file);
    }
    assert(!Compose(*f.channel, input)->Diagnostic()); // Frozen composition performs no IO.
    input = {};
    result.reset();
    assert(!weak_layout.expired() && !weak_unit.expired());
    // Final owner copy is the only reason the output and all input leases remain alive.
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (f.budget->Stats().active) {
        assert(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(1ms);
    }
    assert(f.budget->Stats().leases == 5); // Loading, Layout, two Views, composition.
    view = PrepareComponent("Text(\"replaced\")");
    while (f.budget->Stats().leases) {
        assert(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(1ms);
    }
    assert(weak_layout.expired() && weak_unit.expired());
    assert(std::get<PreparedLayout>(candidate.Payload()).Slots().size() == 3);
    assert(!std::filesystem::exists(f.root.path / "Absent.prism"));
}

void CheckLayoutErrors()
{
    Fixture f;
    for (const auto &body : {"U.Slot()", "U.Slot(component:1)", "U.Slot(component:\"bad/id\")",
                             "U.HStack { U.Slot(component:\"x\") U.Slot(component:\"x\") }",
                             "U.Slot(component:\"x\") { U.Slot(component:\"y\") }",
                             "U.Card { U.Visual { U.Slot(component:\"x\") } }",
                             "U.Slot(component:\"x\") { U.Button(\"Go\") }",
                             "U.Slot(component:\"x\") { U.TextField(\"Edit\") }",
                             "U.Slot(component:\"x\") { U.ScrollView { U.Text(\"Scroll\") } }",
                             "U.Slot(component:\"x\") { U.RadioGroup { U.Radio(\"x\") } }",
                             "U.Slot(component:$name)"}) {
        Write(f.root, "Bad.prism",
              "import Prism.Controls as U; import Prism.Core as C; "
              "export document Main(name:C.String=\"x\") {" +
                  std::string(body) + "}");
        const auto output =
            Prepare(*f.channel, Request(f.root, "Bad.prism#Main", FrontendKind::Layout));
        assert(output->Diagnostic() && !output->Candidate());
        assert(output->Diagnostic()->source.source_path.find("Bad.prism") != std::string::npos);
    }
    auto ordinary = Prepare(*f.channel, Request(f.root, "Layout.prism#Frame", FrontendKind::View));
    assert(ordinary->Diagnostic() && !ordinary->Candidate());
    auto prepared =
        Prepare(*f.channel, Request(f.root, "Layout.prism#Frame", FrontendKind::Layout));
    assert(prepared->Candidate() && !prepared->IsPublished());
    try {
        prepared->Layout();
        assert(false);
    } catch (const std::logic_error &) {
    }
    Write(f.root, "Animated.prism", R"(import Prism.Controls as U;
export document Main { U.Slot(component:"first") {
 U.Visual(opacity:0.5) { U.Text("Loading") }
 .transition(property:"opacity",durationMs:120,easing:"linear")
} })");
    const auto animated =
        Publish(*f.channel, Request(f.root, "Animated.prism#Main", FrontendKind::Layout));
    assert(animated->Layout().Body().Root().children[0].transitions.size() == 1);
}

void CheckRegisteredSlotAndGeometryPaths()
{
    Fixture f;
    CatalogBuilder builder;
    RegisterStandardDsl(builder);
    builder.AddModule({{"Other.Controls"}, {{"Prism.Controls"}, {"Prism.Core"}}});
    auto identity = *StandardDslCatalog()->FindProperty("component");
    identity.key = {{"Other.Controls"}, {1}};
    identity.name = "mount";
    builder.AddProperty(identity);
    auto slot = *StandardDslCatalog()->FindType("Slot");
    slot.key = {{"Other.Controls"}, {2}};
    slot.name = "MountPoint";
    std::replace(slot.properties.begin(), slot.properties.end(), *slot.slot_component,
                 identity.key);
    slot.slot_component = identity.key;
    slot.required_properties = {identity.key};
    slot.allowed_properties = 0;
    builder.AddType(slot);
    const auto catalog = builder.Freeze();
    auto invalid = slot;
    invalid.key.symbol = {3};
    invalid.name = "BrokenMount";
    invalid.slot_component.reset();
    builder.AddType(invalid);
    try {
        builder.Freeze();
        assert(false);
    } catch (const CatalogError &error) {
        assert(error.Code() == CatalogErrorCode::InvalidDescriptor);
    }
    // Use a registered geometry declaration, consumed before final child paths are assigned.
    auto text = std::string(R"(import Other.Controls as X; import Prism.Controls as U;
import Prism.Core as C;
component Project(children:C.Nodes) { U.Card { C.Content($children) } }
export document Main { Project { U.HStack {
 U.Contour { U.Move(x:0,y:0) U.Line(x:80,y:0) U.Line(x:0,y:60) }
 X.MountPoint(mount:"first") X.MountPoint(mount:"second")
} } })");
    Write(f.root, "Custom.prism", text);
    auto request = Request(f.root, "Custom.prism#Main", FrontendKind::Layout, catalog);
    request.frontend.application.dependencies.push_back({"Other.Controls"});
    auto result = Publish(*f.channel, std::move(request));
    const auto layout = result->Layout();
    assert(layout.Slots()[0].node_path == std::vector<std::size_t>({0, 0}));
    assert(layout.Slots()[1].node_path == std::vector<std::size_t>({0, 1}));
    assert(layout.Body().Root().children[0].children[0].property_contract);
}

void CheckCompositionFailures()
{
    Fixture f;
    const auto input = f.Inputs();
    auto bad = input;
    bad.critical.pop_back();
    assert(Compose(*f.channel, bad)->Diagnostic());
    bad = input;
    bad.critical.push_back(bad.critical.front());
    assert(Compose(*f.channel, bad)->Diagnostic());
    bad = input;
    bad.critical[0].id = "later";
    assert(Compose(*f.channel, bad)->Diagnostic());
    bad = input;
    bad.critical[0].view = bad.critical[1].view;
    assert(Compose(*f.channel, bad)->Diagnostic());
    bad = input;
    Write(f.root, "Layout.prism",
          "import Prism.Controls as U; export document Frame { U.Text(\"none\") }");
    bad.layout = Publish(*f.channel, Request(f.root, "Layout.prism#Frame", FrontendKind::Layout));
    assert(Compose(*f.channel, bad)->Diagnostic());
    Write(f.root, "Layout.prism", layout_text);

    Write(f.root, "First.prism", R"(import Prism.Controls as U; import Prism.Core as C;
export document Article(unused:C.Number) { U.Text("Ready") })");
    bad = input;
    bad.critical[1].view =
        Publish(*f.channel, Request(f.root, "First.prism#Article", FrontendKind::View));
    assert(Compose(*f.channel, bad)->Diagnostic());
    Write(f.root, "First.prism", R"(import Prism.Controls as U; import Prism.Core as C;
export document Article(title:C.Number) { U.Text("Ready") })");
    bad.critical[1].view =
        Publish(*f.channel, Request(f.root, "First.prism#Article", FrontendKind::View));
    assert(Compose(*f.channel, bad)->Diagnostic());

    bad = input;
    auto other = Request(f.root, "First.prism#Article", FrontendKind::View);
    other.frontend.application.id = {"Other"};
    bad.critical[1].view = Publish(*f.channel, other);
    assert(Compose(*f.channel, bad)->Diagnostic());
    bad = input;
    other = Request(f.root, "First.prism#Article", FrontendKind::View);
    other.frontend.capabilities = {"Raster"};
    bad.critical[1].view = Publish(*f.channel, other);
    assert(Compose(*f.channel, bad)->Diagnostic());

    Root other_root;
    Write(other_root, "First.prism", first_text);
    bad = input;
    bad.critical[1].view =
        Publish(*f.channel, Request(other_root, "First.prism#Article", FrontendKind::View));
    const auto different_root = Compose(*f.channel, bad);
    assert(different_root->Diagnostic() &&
           different_root->Diagnostic()->message.find("source locations") != std::string::npos);

    bad = input;
    bad.layout = input.loading;
    Invalid([&] { MakeFrontendCompositionTask(bad); });
    bad = input;
    bad.layout = Prepare(*f.channel, Request(f.root, "Layout.prism#Frame", FrontendKind::Layout));
    Invalid([&] { MakeFrontendCompositionTask(bad); });
    bad = input;
    bad.package_root = "relative";
    Invalid([&] { MakeFrontendCompositionTask(bad); });
    bad = input;
    bad.id = 0;
    Invalid([&] { MakeFrontendCompositionTask(bad); });
    bad = input;
    bad.result_bytes = 33 * mib;
    Invalid([&] { MakeFrontendCompositionTask(bad); });
    bad = input;
    bad.result_bytes = 1;
    const auto failure = Run(*f.channel, MakeFrontendCompositionTask(bad));
    assert(failure.error && failure.error->code == TaskErrorCode::Budget);
    assert(
        !Compose(*f.channel, input)->Diagnostic()); // Failed candidates never mutate prior inputs.
}

void CheckQueuedCancellation()
{
    Fixture f;
    auto input = f.Inputs();
    std::weak_ptr<const FrontendTaskOutput> weak = input.layout;
    auto blocking = f.budget->Acquire(160 * mib, TaskPriority::Critical);
    assert(blocking);
    assert(f.channel->Submit(MakeFrontendCompositionTask(std::move(input))) ==
           TaskSubmitResult::Accepted);
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (f.budget->Stats().waiting == 0) {
        assert(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(1ms);
    }
    assert(!weak.expired());
    f.channel->Cancel(3);
    const auto completion = Take(*f.channel);
    assert(completion.error && completion.error->code == TaskErrorCode::Cancelled);
    blocking.reset();
    while (!weak.expired() || f.budget->Stats().leases) {
        assert(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(1ms);
    }
}

void CheckSharedSourceChangesAndLargeClosure()
{
    Fixture f;
    Write(f.root, "Shared.prism", R"(import Prism.Controls as U;
export component Title() { U.Text("OLD") })");
    const std::string with_shared = R"(import "./Shared.prism" as S;
export document Article { S.Title() })";
    Write(f.root, "First.prism", with_shared);
    Write(f.root, "Second.prism", with_shared);
    auto input = f.Inputs();
    assert(!Compose(*f.channel, input)->Diagnostic());
    Write(f.root, "Shared.prism", R"(import Prism.Controls as U;
export component Title() { U.Text("NEW") })");
    input.critical[0].view =
        Publish(*f.channel, Request(f.root, "Second.prism#Article", FrontendKind::View));
    const auto mismatch = Compose(*f.channel, input);
    assert(mismatch->Diagnostic() &&
           mismatch->Diagnostic()->message.find("snapshot") != std::string::npos);
    input.critical[1].view =
        Publish(*f.channel, Request(f.root, "First.prism#Article", FrontendKind::View));
    assert(!Compose(*f.channel, input)->Diagnostic());
    // Each file is within 1 MiB; the legitimate imported closure exceeds 1 MiB.
    Write(f.root, "Shared.prism", std::string(600 * 1024, ' ') + R"(import Prism.Controls as U;
export component Title() { U.Text("LARGE") })");
    Write(f.root, "First.prism", std::string(600 * 1024, ' ') + with_shared);
    input = f.Inputs();
    assert(input.critical[1].view->View().SourceBytes() > mib);
    const auto large = Compose(*f.channel, input);
    assert(!large->Diagnostic() && large->View().SourceBytes() > mib);
}

void CheckPackContainerChanges()
{
    Fixture f;
    const auto pack = [&f](std::string second) {
        Write(f.root, "Frontend.prismres",
              BuildResourcePack(
                  {{"Start.prism", SourceEntryKind::Text, "text/x-prism", plan_text},
                   {"Layout.prism", SourceEntryKind::Text, "text/x-prism", layout_text},
                   {"First.prism", SourceEntryKind::Text, "text/x-prism", first_text},
                   {"Second.prism", SourceEntryKind::Text, "text/x-prism", std::move(second)}}));
    };
    const auto publish = [&f](std::string path, FrontendKind kind) {
        auto request = Request(f.root, std::move(path), kind);
        request.sources.providers = {
            FrontendPackSource{{"app"}, (f.root.path / "Frontend.prismres").string()}};
        return Publish(*f.channel, std::move(request));
    };
    pack(second_text);
    FrontendCompositionRequest input{
        3,
        publish("Start.prism#Start", FrontendKind::Loading),
        publish("Layout.prism#Frame", FrontendKind::Layout),
        {{"first", publish("First.prism#Article", FrontendKind::View)},
         {"second", publish("Second.prism#Article", FrontendKind::View)}},
        f.root.path};
    assert(!Compose(*f.channel, input)->Diagnostic());
    pack(second_text + "\n");
    input.critical[1].view = publish("Second.prism#Article", FrontendKind::View);
    const auto mismatch = Compose(*f.channel, input);
    assert(mismatch->Diagnostic() &&
           mismatch->Diagnostic()->message.find("container snapshots") != std::string::npos);
}
} // namespace

int main()
{
    CheckCompositionAndRetention();
    CheckLayoutErrors();
    CheckRegisteredSlotAndGeometryPaths();
    CheckCompositionFailures();
    CheckQueuedCancellation();
    CheckSharedSourceChangesAndLargeClosure();
    CheckPackContainerChanges();
    std::cout << "Registered layout, typed critical composition and publication leases passed\n";
}
