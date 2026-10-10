#include "fixtures/png_bytes.hpp"
#include "prism/runtime/frontend_task.hpp"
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
const std::string view = "import Prism.Controls as U; export document Main { U.Text(\"Ready\") }";

struct Root {
    std::filesystem::path path;

    Root()
    {
        auto pattern =
            (std::filesystem::temp_directory_path() / "prism-frontend-task-XXXXXX").string();
        assert(mkdtemp(pattern.data()));
        path = pattern;
    }

    ~Root()
    {
        std::filesystem::remove_all(path);
    }
};

void Write(const std::filesystem::path &path, std::string_view bytes)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary);
    file.write(bytes.data(), bytes.size());
    assert(file.good());
}

FrontendTaskRequest Request(const Root &root, std::uint64_t id = 1)
{
    FrontendTaskRequest request;
    request.id = id;
    request.sources.providers.push_back(FrontendDirectorySource{{"app"}, root.path.string()});
    request.frontend.application = {{"App"}, {"app"}, "", {{"Prism.Controls"}}};
    request.frontend.entry = {"Master", "Main.prism#Main"};
    return request;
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

template <typename F> void Await(F condition)
{
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (!condition()) {
        assert(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(1ms);
    }
}

template <typename F> void Invalid(F operation)
{
    try {
        operation();
        assert(false);
    } catch (const std::invalid_argument &) {
    }
}

std::shared_ptr<const FrontendTaskOutput> Run(TaskChannel &channel, TaskRequest request)
{
    assert(channel.Submit(std::move(request)) == TaskSubmitResult::Accepted);
    auto completion = Take(channel);
    if (completion.error) {
        std::cerr << completion.error->message << '\n';
    }
    assert(!completion.error);
    auto output = std::dynamic_pointer_cast<const FrontendTaskOutput>(completion.output);
    assert(output);
    return output;
}

void CheckReservationAndRetention()
{
    Root root;
    Write(root.path / "Main.prism", view);
    auto budget = SessionTaskBudget::Create();
    TaskScheduler scheduler(budget);
    const auto channel = scheduler.OpenChannel(2, 1, false);
    auto task = MakeFrontendTask(Request(root));
    assert(task.reserve_bytes >= 104 * mib && task.reserve_bytes < 105 * mib);
    auto prepared = Run(*channel, std::move(task));
    assert(prepared->Candidate() && !prepared->Diagnostic() && !prepared->IsPublished());
    assert(prepared->RetainedBytes() > prepared->Candidate()->SourceBytes());
    assert(prepared->SourceContextBytes() > 0);
    try {
        prepared->View();
        assert(false);
    } catch (const std::logic_error &) {
    }
    assert(budget->Stats().retained_bytes == prepared->RetainedBytes());

    auto published = Run(*channel, MakeFrontendPublicationTask(2, prepared));
    assert(published->IsPublished() && published->Candidate() && !published->Diagnostic());
    assert(published->Candidate()->ContentLock() == prepared->Candidate()->ContentLock());
    assert(published->RetainedBytes() < prepared->RetainedBytes());
    assert(prepared->RetainedBytes() - published->RetainedBytes() ==
           prepared->SourceContextBytes());
    std::optional<PreparedComponent> installed = published->View();
    const auto retained = published->RetainedBytes();
    std::weak_ptr<const FrontendTaskOutput> weak = published;
    prepared.reset();
    published.reset();
    Await([&] { return budget->Stats().retained_bytes == retained; });
    assert(!weak.expired());
    assert(LinkComponent(*installed).kind == Kind::Text);
    installed.reset();
    Await([&] { return budget->Stats().leases == 0; });
    assert(weak.expired());
}

void CheckAdmissionBeforeIoAndCancellation()
{
    Root root;
    // This directory does not exist until the worker is waiting for admission.
    const auto late = root.path / "late";
    auto request = Request(root);
    request.sources.providers = {FrontendDirectorySource{{"app"}, late.string()}};
    auto budget = SessionTaskBudget::Create({2, 128 * mib, mib});
    auto blocker = budget->Acquire(128 * mib, TaskPriority::Critical);
    TaskScheduler scheduler(budget);
    const auto channel = scheduler.OpenChannel(2, 1, false);
    assert(channel->Submit(MakeFrontendTask(request)) == TaskSubmitResult::Accepted);
    Await([&] { return budget->Stats().waiting == 1; });
    Write(late / "Main.prism", view);
    blocker.reset();
    auto completion = Take(*channel);
    assert(!completion.error);
    auto output = std::dynamic_pointer_cast<const FrontendTaskOutput>(completion.output);
    assert(output && output->Candidate() && !output->Diagnostic());
    completion.output.reset();
    output.reset();
    Await([&] { return budget->Stats().leases == 0; });

    blocker = budget->Acquire(128 * mib, TaskPriority::Critical);
    request.id = 2;
    assert(channel->Submit(MakeFrontendTask(request)) == TaskSubmitResult::Accepted);
    Await([&] { return budget->Stats().waiting == 1; });
    channel->Cancel(2);
    completion = Take(*channel);
    assert(completion.error && completion.error->code == TaskErrorCode::Cancelled);
    assert(!completion.output);
    blocker.reset();
    Await([&] { return budget->Stats().leases == 0; });
}

void CheckSourceChangesAndPreservedView()
{
    Root root;
    Write(root.path / "Main.prism", view);
    auto budget = SessionTaskBudget::Create();
    TaskScheduler scheduler(budget);
    const auto channel = scheduler.OpenChannel();
    auto original = Run(*channel, MakeFrontendTask(Request(root)));
    auto published = Run(*channel, MakeFrontendPublicationTask(2, original));
    const auto installed = published->View();

    for (const bool remove : {false, true}) {
        if (remove) {
            std::filesystem::remove(root.path / "Main.prism");
        } else {
            Write(root.path / "Main.prism", view + "changed");
        }
        const auto failed = Run(*channel, MakeFrontendPublicationTask(remove ? 4 : 3, original));
        assert(!failed->Candidate() && !failed->IsPublished() && failed->Diagnostic());
        assert(failed->Diagnostic()->stage == LoadStage::Read);
        assert(failed->Diagnostic()->source.source_path.ends_with("/Main.prism"));
        try {
            failed->View();
            assert(false);
        } catch (const LoadFailure &) {
        }
        assert(LinkComponent(installed).kind == Kind::Text);
    }
}

void CheckIndependentClosures()
{
    Root root;
    Write(root.path / "Preview.prism", view);
    Write(root.path / "Main.prism", "Broken {");
    Write(root.path / "unused/prism.module.json", "also broken");
    TaskScheduler scheduler;
    auto first = scheduler.OpenChannel();
    auto second = scheduler.OpenChannel();
    auto preview = Request(root);
    preview.frontend.entry = {"Preview", "Preview.prism#Main"};
    auto master = Request(root, 2);
    master.sources.modules.push_back({{"app"}, "unused/prism.module.json"});
    assert(first->Submit(MakeFrontendTask(preview)) == TaskSubmitResult::Accepted);
    assert(second->Submit(MakeFrontendTask(master)) == TaskSubmitResult::Accepted);
    const auto first_completion = Take(*first);
    const auto second_completion = Take(*second);
    auto a = std::dynamic_pointer_cast<const FrontendTaskOutput>(first_completion.output);
    auto b = std::dynamic_pointer_cast<const FrontendTaskOutput>(second_completion.output);
    assert(a && a->Candidate() && !a->Diagnostic());
    assert(b && !b->Candidate() && b->Diagnostic());
    const auto result = Run(*first, MakeFrontendPublicationTask(3, a));
    assert(result->IsPublished() && result->View().SourceBytes() == view.size());
}

void CheckQueuedPublicationCancellation()
{
    Root root;
    Write(root.path / "Main.prism", view);
    auto budget = SessionTaskBudget::Create({2, 128 * mib, mib});
    TaskScheduler scheduler(budget);
    const auto channel = scheduler.OpenChannel(2, 1, false);
    auto prepared = Run(*channel, MakeFrontendTask(Request(root)));
    auto blocker = budget->Acquire(128 * mib - prepared->RetainedBytes(), TaskPriority::Critical);
    std::weak_ptr<const FrontendTaskOutput> weak = prepared;
    assert(channel->Submit(MakeFrontendPublicationTask(2, prepared)) == TaskSubmitResult::Accepted);
    prepared.reset();
    Await([&] { return budget->Stats().waiting == 1; });
    assert(!weak.expired());
    channel->Cancel(2);
    const auto completion = Take(*channel);
    assert(!completion.output && completion.error);
    assert(completion.error->code == TaskErrorCode::Cancelled);
    Await([&] { return weak.expired(); });
    blocker.reset();
    Await([&] { return budget->Stats().leases == 0; });
}

void CheckMixedSourcesAndPackAccounting()
{
    Root root;
    const std::string manifest =
        R"({"id":"Example.Widgets","requires":[{"module":"Prism.Controls"}],"exports":[{"name":"Card","kind":"component","source":"Card.prism","symbol":"Card"}],"resources":[{"authority":"example.widgets","source":"."}]})";
    const auto bytes = BuildResourcePack(
        {{"prism.module.json", SourceEntryKind::Text, "application/json", manifest},
         {"Card.prism", SourceEntryKind::Text, "text/x-prism",
          "import Prism.Controls as U; export component Card() { U.Text(\"Card\") }"},
         {"cover.png", SourceEntryKind::Image, "image/png", module_test::PngBytes()},
         {"unused.bin", SourceEntryKind::Binary, "application/octet-stream",
          std::string(mib, 'x')}});
    Write(root.path / "widgets.pack", bytes);
    const auto file =
        ResourcePackProvider::OpenFile({"widgets"}, (root.path / "widgets.pack").string());
    const auto embedded = ResourcePackProvider::Embed({"widgets"}, bytes);
    assert(file->Size() == embedded->Size());
    assert(file->RetainedBytes() < mib);
    assert(embedded->RetainedBytes() >= file->RetainedBytes() + mib);
    MemorySourceProvider memory({"memory"}, {{"large", std::string(mib, 'x')}});
    assert(memory.RetainedBytes() > mib);

    Write(root.path / "Main.prism", R"(import Prism.Controls as U;
import Example.Widgets as W; import resource "res://example.widgets/cover.png" as Cover;
export document Main { U.VStack { W.Card() U.Image(Cover) } })");
    auto request = Request(root);
    request.sources.providers.push_back(
        FrontendPackSource{{"widgets"}, (root.path / "widgets.pack").string()});
    request.sources.modules.push_back({{"widgets"}, "prism.module.json"});
    request.frontend.application.dependencies.push_back({"Example.Widgets"});
    TaskScheduler scheduler;
    const auto channel = scheduler.OpenChannel();
    auto prepared = Run(*channel, MakeFrontendTask(request));
    assert(prepared->Candidate() && !prepared->Diagnostic());
    assert(prepared->SourceContextBytes() < mib);
    auto published = Run(*channel, MakeFrontendPublicationTask(2, prepared));
    assert(published->IsPublished());
    assert(published->View().Images()[0].resource->bytes->bytes == module_test::PngBytes());

    Write(root.path / "widgets.pack", bytes + "changed");
    const auto rejected = Run(*channel, MakeFrontendPublicationTask(3, prepared));
    assert(rejected->Diagnostic() && !rejected->Candidate());
    assert(rejected->Diagnostic()->source.source_path.starts_with("pack://"));
}

void CheckBudgetFailuresAndInvalidInputs()
{
    Root root;
    Write(root.path / "Main.prism", view);
    auto budget = SessionTaskBudget::Create();
    TaskScheduler scheduler(budget);
    const auto channel = scheduler.OpenChannel(2, 1, false);
    for (const bool source : {true, false}) {
        auto request = Request(root, source ? 1 : 2);
        if (source) {
            request.limits.sources_bytes = 1;
        } else {
            request.limits.result_bytes = 1;
        }
        assert(channel->Submit(MakeFrontendTask(request)) == TaskSubmitResult::Accepted);
        const auto failed = Take(*channel);
        assert(!failed.output && failed.error && failed.error->code == TaskErrorCode::Budget);
        Await([&] { return budget->Stats().leases == 0; });
    }
    auto malformed = Request(root, 3);
    malformed.limits.result_bytes = 1;
    Write(root.path / "Main.prism", "Broken {");
    assert(channel->Submit(MakeFrontendTask(malformed)) == TaskSubmitResult::Accepted);
    const auto rejected_diagnostic = Take(*channel);
    assert(!rejected_diagnostic.output && rejected_diagnostic.error);
    assert(rejected_diagnostic.error->code == TaskErrorCode::Budget);
    Await([&] { return budget->Stats().leases == 0; });
    auto request = Request(root);
    request.id = 0;
    Invalid([&] { MakeFrontendTask(request); });
    request = Request(root);
    request.limits.workspace_bytes = 1;
    Invalid([&] { MakeFrontendTask(request); });
    request = Request(root);
    request.sources.providers.push_back(request.sources.providers.front());
    Invalid([&] { MakeFrontendTask(request); });
    request = Request(root);
    request.sources.modules.push_back({{"app"}, "../escape.json"});
    try {
        MakeFrontendTask(request);
        assert(false);
    } catch (const SourceError &) {
    }
    request = Request(root);
    request.frontend.capabilities.push_back(std::string(65 * 1024, 'x'));
    Invalid([&] { MakeFrontendTask(request); });
    Invalid([&] { MakeFrontendPublicationTask(1, {}); });
}

void CheckLoadingTask()
{
    Root root;
    Write(root.path / "Main.prism", R"(import Prism.Loading as L;
export document Main { L.Interface(layout:"absent-layout.prism") {
 L.Component(id:"Body",source:"absent-body.prism",phase:L.Phase.Critical)
 L.Component(id:"Later",source:"absent-later.prism",phase:L.Phase.Deferred,after:["Body"])
} })");
    auto request = Request(root);
    request.frontend.application.dependencies = {{"Prism.Loading"}};
    request.frontend.kind = FrontendKind::Loading;
    TaskScheduler scheduler;
    const auto channel = scheduler.OpenChannel();
    const auto prepared = Run(*channel, MakeFrontendTask(request));
    assert(prepared->Candidate() && !prepared->Diagnostic());
    const auto published = Run(*channel, MakeFrontendPublicationTask(2, prepared));
    assert(published->IsPublished());
    const auto &loading = std::get<LoadDefinition>(published->Candidate()->Payload());
    assert(loading.components.size() == 2);
    assert(loading.components[1].phase == LoadPhase::Deferred);
    assert(published->Candidate()->ContentLock().sources.size() == 1);
    try {
        published->View();
        assert(false);
    } catch (const std::logic_error &) {
    }
    Invalid([&] { MakeFrontendPublicationTask(3, published); });
}
} // namespace

int main()
{
    CheckReservationAndRetention();
    CheckAdmissionBeforeIoAndCancellation();
    CheckSourceChangesAndPreservedView();
    CheckIndependentClosures();
    CheckQueuedPublicationCancellation();
    CheckMixedSourcesAndPackAccounting();
    CheckBudgetFailuresAndInvalidInputs();
    CheckLoadingTask();
    std::cout << "Frontend task admission, publication, retention and cancellation passed\n";
}
