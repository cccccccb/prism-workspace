#include "prism/runtime/master_load_session.hpp"
#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <poll.h>
#include <thread>
#include <unistd.h>
using namespace prism::runtime;
using namespace std::chrono_literals;

namespace {
struct Package {
    std::filesystem::path root;

    Package()
    {
        auto pattern =
            (std::filesystem::temp_directory_path() / "prism-master-module-XXXXXX").string();
        assert(mkdtemp(pattern.data()));
        root = pattern;
        Write("Start.prism", R"(import Prism.Loading as L;
export document Start { L.Interface(layout:"Layout.prism#Frame") {
 L.Binding(name:"title",type:"string",initial:"Ready")
 L.Component(id:"first",source:"First.prism#Article",phase:"critical")
 L.Component(id:"second",source:"Second.prism#Article",phase:"critical",after:["first"])
 L.Component(id:"later",source:"Later.prism#Article",phase:"deferred",after:["second"])
 L.Component(id:"last",source:"Last.prism#Article",phase:"deferred",after:["later"])
} })");
        Write("Layout.prism", R"(import Prism.Controls as U;
export document Frame { U.VStack { U.Slot(component:"first") U.Slot(component:"second")
 U.Slot(component:"later") { U.Text("Wait") } U.Slot(component:"last") } })");
        Write("First.prism", R"(import Prism.Controls as U; import Prism.Core as C;
export document Article(title:C.String) { U.Text($title) })");
        Write("Second.prism",
              R"(import Prism.Controls as U; export document Article { U.Text("SECOND") })");
    }

    ~Package()
    {
        std::filesystem::remove_all(root);
    }

    void Write(std::string_view file, std::string_view text)
    {
        std::ofstream out(root / file);
        out << text;
        assert(out.good());
    }

    MasterLoadRequest Request(std::string path = "Start.prism#Start",
                              FrontendKind kind = FrontendKind::Loading)
    {
        FrontendTaskRequest frontend;
        frontend.id = 1;
        frontend.sources.providers.push_back(FrontendDirectorySource{{"app"}, root.string()});
        frontend.sources.package_root = root.string();
        frontend.frontend.application = {
            {"App"}, {"app"}, "", {{"Prism.Controls"}, {"Prism.Core"}, {"Prism.Loading"}}};
        frontend.frontend.entry = {"master", std::move(path)};
        frontend.frontend.kind = kind;
        frontend.limits = SmallFrontendTaskLimits();
        return {{1, 1}, std::move(frontend), root};
    }
};

void Pump(MasterLoadSession &session)
{
    pollfd fd{session.Fd(), POLLIN, 0};
    const auto result = poll(&fd, 1, 10);
    assert(result >= 0);
}

MasterLoadCompletion Await(MasterLoadSession &session)
{
    const auto until = std::chrono::steady_clock::now() + 5s;
    do {
        if (auto result = session.TakeCompletion()) {
            return std::move(*result);
        }
        Pump(session);
    } while (std::chrono::steady_clock::now() < until);
    assert(false);
    return {};
}

void Graph()
{
    Package p;
    auto budget = SessionTaskBudget::Create();
    auto scheduler = std::make_shared<TaskScheduler>(budget);
    {
        MasterLoadSession session(scheduler);
        assert(session.Submit(p.Request()) == LoadSubmitResult::Accepted);
        assert(session.Submit(p.Request()) == LoadSubmitResult::Busy);
        auto result = Await(session);
        if (result.diagnostic) {
            std::cerr << result.diagnostic->message << '\n';
        }
        assert(result.prepared && !result.diagnostic && result.plan && !result.plan->legacy);
        assert(result.prepared->Root().children[0].region == "first");
        assert(result.prepared->Root().children[1].region == "second");
        assert(session.Stats().critical_prepared == 2 && !session.Stats().deferred_started);
        // Deferred files do not exist until after critical composition and presentation.
        assert(!session.TakeRegionCompletion());
        p.Write("Later.prism",
                R"(import Prism.Controls as U; export document Article { U.Text("LATER") })");
        p.Write("Last.prism",
                R"(import Prism.Controls as U; export document Article { U.Text("LAST") })");
        session.MasterPresented({1, 2});
        assert(!session.Stats().deferred_started);
        session.MasterPresented({1, 1});
        const auto until = std::chrono::steady_clock::now() + 5s;
        std::vector<std::string> arrived;
        while (arrived.size() != 2 && std::chrono::steady_clock::now() < until) {
            if (auto region = session.TakeRegionCompletion()) {
                if (region->diagnostic) {
                    std::cerr << region->diagnostic->message << '\n';
                }
                assert(region->prepared && !region->diagnostic);
                arrived.push_back(region->component);
            }
            Pump(session);
        }
        assert(arrived == std::vector<std::string>({"later", "last"}));
        assert(session.Stats().deferred_prepared == 2);
        session.Stop();
        assert(budget->Stats().retained_leases > 0); // consumer still owns result
        result = {};
    }
    assert(budget->Stats().leases == 0);
}

void DeferredFailure()
{
    Package p;
    MasterLoadSession session({});
    assert(session.Submit(p.Request()) == LoadSubmitResult::Accepted);
    auto result = Await(session);
    assert(result.prepared);
    session.MasterPresented({1, 1});
    const auto until = std::chrono::steady_clock::now() + 5s;
    std::vector<std::string> failed;
    while (failed.size() < 2 && std::chrono::steady_clock::now() < until) {
        if (auto region = session.TakeRegionCompletion()) {
            assert(!region->prepared && region->diagnostic);
            failed.push_back(region->component);
        }
        Pump(session);
    }
    assert(failed == std::vector<std::string>({"later", "last"}));
    assert(result.prepared && session.Stats().critical_ready);
}

void DeferredSnapshotAndAnchor()
{
    Package p;
    p.Write("Shared.prism", R"(import Prism.Controls as U;
export component Shared() { U.Text("Original") })");
    const auto shared = R"(import "./Shared.prism" as S;
export document Article { S.Shared() })";
    p.Write("First.prism", shared);
    p.Write("Later.prism", shared);
    MasterLoadSession session({});
    assert(session.Submit(p.Request()) == LoadSubmitResult::Accepted);
    auto result = Await(session);
    assert(result.prepared);
    p.Write("Shared.prism", R"(import Prism.Controls as U;
export component Shared() { U.Text("Changed") })");
    session.MasterPresented({1, 1});
    const auto until = std::chrono::steady_clock::now() + 5s;
    std::optional<MasterRegionCompletion> region;
    while (!region && std::chrono::steady_clock::now() < until) {
        region = session.TakeRegionCompletion();
        Pump(session);
    }
    assert(region && region->component == "later" && region->diagnostic && !region->prepared);
    assert(region->diagnostic->message.find("snapshot differs") != std::string::npos);
    session.Stop();

    p.Write("Layout.prism", R"(import Prism.Controls as U;
export document Frame { U.VStack { U.Slot(component:"first") U.Slot(component:"second")
 U.Slot(component:"later") U.Slot(component:"last")
 U.Tooltip("absent-action",width:120,height:40) { U.Text("Missing") } } })");
    MasterLoadSession invalid({});
    assert(invalid.Submit(p.Request()) == LoadSubmitResult::Accepted);
    const auto failed = Await(invalid);
    assert(failed.diagnostic && !failed.prepared);
    assert(failed.diagnostic->message.find("anchor action") != std::string::npos);
}

void FailuresAndView()
{
    Package p;
    for (const auto &path : {"Absent.prism", "Invalid.prism"}) {
        p.Write("Invalid.prism", "export document Default { Undefined() }");
        MasterLoadSession session({});
        assert(session.Submit(p.Request(path, FrontendKind::View)) == LoadSubmitResult::Accepted);
        const auto result = Await(session);
        assert(!result.prepared && result.diagnostic);
    }
    {
        MasterLoadSession session({});
        assert(session.Submit(p.Request("Second.prism#Article", FrontendKind::View)) ==
               LoadSubmitResult::Accepted);
        const auto result = Await(session);
        assert(result.prepared && !result.plan && !result.diagnostic);
    }
    {
        MasterLoadSession session({});
        assert(session.Submit(p.Request()) == LoadSubmitResult::Accepted);
        session.Cancel({1, 1});
        const auto result = Await(session);
        assert(result.diagnostic && result.diagnostic->stage == LoadStage::Cancelled);
        session.Stop();
        assert(session.Submit(p.Request()) == LoadSubmitResult::Closed);
    }
    {
        auto budget = SessionTaskBudget::Create({2, 64ULL * 1024 * 1024, 32ULL * 1024 * 1024});
        MasterLoadSession session(std::make_shared<TaskScheduler>(budget));
        assert(session.Submit(p.Request()) == LoadSubmitResult::Accepted);
        const auto result = Await(session);
        assert(result.diagnostic && !result.prepared);
    }
}
} // namespace

int main()
{
    Graph();
    DeferredFailure();
    DeferredSnapshotAndAnchor();
    FailuresAndView();
    std::cout << "Module Master graph, published View, deferred dependency/failure, cancellation "
                 "and leases passed\n";
}
