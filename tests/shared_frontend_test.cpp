#include "fixtures/resource_root.hpp"
#include "fixtures/shared_panel.hpp"
#include "prism/runtime/master_load_session.hpp"
#include "prism/runtime/owner_feedback_panel.hpp"
#include "prism/runtime/owner_file_panel.hpp"
#include "prism/runtime/owner_task_panel.hpp"
#include "prism/sdk/shared_frontend.hpp"
#include <chrono>
#include <poll.h>
#include <thread>
#include <unistd.h>

using namespace prism;
using namespace prism::runtime;
using namespace std::chrono_literals;

namespace {
MasterLoadCompletion Await(MasterLoadSession &session)
{
    const auto until = std::chrono::steady_clock::now() + 5s;
    while (std::chrono::steady_clock::now() < until) {
        if (auto completion = session.TakeCompletion()) {
            return std::move(*completion);
        }
        pollfd fd{session.Fd(), POLLIN, 0};
        assert(poll(&fd, 1, 10) >= 0);
    }
    assert(false);
    return {};
}

TaskCompletion Await(TaskChannel &channel)
{
    const auto until = std::chrono::steady_clock::now() + 5s;
    while (std::chrono::steady_clock::now() < until) {
        if (auto completion = channel.TakeCompletion()) {
            return std::move(*completion);
        }
        pollfd fd{channel.Fd(), POLLIN, 0};
        assert(poll(&fd, 1, 10) >= 0);
    }
    assert(false);
    return {};
}

void CheckModels(const PreparedComponent &view, const BindingValues &defaults)
{
    assert(view.Root().model_contract);
    for (const auto &model : view.Root().model_contract->slots) {
        const auto found = defaults.find(model.name);
        assert(found != defaults.end() && model.initial && *model.initial == found->second);
        for (const auto &constraint : model.constraints) {
            assert(constraint.Accepts(found->second));
        }
    }
    assert(view.Root().component_trace && view.SourceBytes() > 0 && view.Images().empty());
}

void CheckRealPanels()
{
    auto budget = SessionTaskBudget::Create();
    auto scheduler = std::make_shared<TaskScheduler>(budget);
    const auto root = tests::ResourceRoot() / "ui";
    for (const auto panel :
         {sdk::SharedPanel::Feedback, sdk::SharedPanel::Task, sdk::SharedPanel::File}) {
        MasterLoadSession session(scheduler);
        assert(session.Submit({{1, 1}, sdk::SharedPanelFrontendRequest(root, panel), root}) ==
               LoadSubmitResult::Accepted);
        auto result = Await(session);
        if (result.diagnostic) {
            throw LoadFailure(*result.diagnostic);
        }
        assert(result.prepared);
        const auto defaults = panel == sdk::SharedPanel::Feedback ? OwnerFeedbackPanelDefaults()
                              : panel == sdk::SharedPanel::Task   ? OwnerTaskPanelDefaults()
                                                                  : OwnerFilePanelDefaults();
        CheckModels(*result.prepared, defaults);
        session.Stop();
        assert(budget->Stats().retained_bytes > 0);
        assert(LinkComponent(*result.prepared).kind == Kind::Box);
        result.prepared.reset();
    }
    scheduler->Stop();
    assert(budget->Stats().retained_bytes == 0 && budget->Stats().reserved_bytes == 0);
}

struct Workspace {
    std::filesystem::path path =
        std::filesystem::temp_directory_path() / ("prism-shared-" + std::to_string(getpid()));

    Workspace()
    {
        std::filesystem::create_directories(path);
        const auto root = tests::ResourceRoot() / "ui";
        std::filesystem::copy_file(root / "owner-feedback-panel.prism",
                                   path / "owner-feedback-panel.prism");
        std::filesystem::copy_file(root / "PanelMetrics.prism", path / "PanelMetrics.prism");
    }

    ~Workspace()
    {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

void CheckPublicationChanges()
{
    Workspace workspace;
    auto scheduler = std::make_shared<TaskScheduler>();
    auto channel = scheduler->OpenChannel();
    assert(channel->Submit(MakeFrontendTask(sdk::SharedPanelFrontendRequest(
               workspace.path, sdk::SharedPanel::Feedback))) == TaskSubmitResult::Accepted);
    auto completion = Await(*channel);
    auto output = std::dynamic_pointer_cast<const FrontendTaskOutput>(completion.output);
    assert(output && output->Candidate() && !output->Diagnostic() && !output->IsPublished());
    assert(output->Candidate()->ContentLock().sources.size() == 2);
    std::ofstream(workspace.path / "PanelMetrics.prism")
        << "import Prism.Core as C; export const ControlGap: C.Number = 9;";
    assert(channel->Submit(MakeFrontendPublicationTask(2, output)) == TaskSubmitResult::Accepted);
    const auto result = Await(*channel);
    const auto rejected = std::dynamic_pointer_cast<const FrontendTaskOutput>(result.output);
    assert(rejected && rejected->Diagnostic() && !rejected->IsPublished());
    channel->Stop();
}

void CheckFailureAndCancel()
{
    Workspace workspace;
    auto scheduler = std::make_shared<TaskScheduler>();
    MasterLoadSession missing(scheduler);
    const auto absent = workspace.path / "absent";
    const auto request = sdk::SharedPanelFrontendRequest(absent, sdk::SharedPanel::Feedback);
    assert(missing.Submit({{1, 1}, request, absent}) == LoadSubmitResult::Accepted);
    const auto failed = Await(missing);
    assert(failed.diagnostic && !failed.prepared);
    MasterLoadSession cancelled(scheduler);
    assert(cancelled.Submit(
               {{2, 1},
                sdk::SharedPanelFrontendRequest(workspace.path, sdk::SharedPanel::Feedback),
                workspace.path}) == LoadSubmitResult::Accepted);
    cancelled.Cancel({2, 1});
    cancelled.Stop();
    assert(!cancelled.TakeCompletion());
}
} // namespace

int main()
{
    CheckRealPanels();
    CheckPublicationChanges();
    CheckFailureAndCancel();
}
