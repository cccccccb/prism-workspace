#include "app_host_p.hpp"
#include "client_application_p.hpp"
#include "fixtures/png_bytes.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <unistd.h>

using namespace prism;
using namespace std::chrono_literals;

namespace {
enum class InjectedFailure { None, Runtime, Load, Launch };
InjectedFailure injected_failure{};
} // namespace

runtime::FrontendTaskRequest RealPackageRequest(
    const launch::AppPackage &, const launch::PackageFrontend &,
    std::string) asm("__real__ZN5prism3sdk22PackageFrontendRequestERKNS_6launch10AppPackageERKNS1_"
                     "15PackageFrontendENSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE");
runtime::FrontendTaskRequest WrappedPackageRequest(
    const launch::AppPackage &, const launch::PackageFrontend &,
    std::string) asm("__wrap__ZN5prism3sdk22PackageFrontendRequestERKNS_6launch10AppPackageERKNS1_"
                     "15PackageFrontendENSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE");

runtime::FrontendTaskRequest WrappedPackageRequest(const launch::AppPackage &package,
                                                   const launch::PackageFrontend &frontend,
                                                   std::string role)
{
    // Inject at the owner-side request boundary, rather than simulating the
    // failure handler. Every normal case uses the real bounded compiler.
    if (role == "master") {
        switch (injected_failure) {
        case InjectedFailure::Runtime:
            throw std::runtime_error("Injected Master request exception");
        case InjectedFailure::Load:
            throw runtime::LoadFailure(
                {runtime::LoadStage::Semantic, {}, 0, "Injected Master load exception"});
        case InjectedFailure::Launch:
            throw launch::LaunchFailure(contracts::LaunchError::InvalidPackage,
                                        "Injected Master launch exception");
        case InjectedFailure::None:
            break;
        }
    }
    return RealPackageRequest(package, frontend, std::move(role));
}

namespace {
struct Package {
    std::filesystem::path root;
    launch::AppPackage value;

    Package()
    {
        auto pattern = (std::filesystem::temp_directory_path() / "prism-overlap-XXXXXX").string();
        assert(mkdtemp(pattern.data()));
        root = pattern;
        Write("Preview.prism", R"(import Prism.Controls as U;
import resource "./cover.png" as Art;
export document Preview { U.VStack { U.Text("Preview") U.Image(Art).width(40).height(40) } })");
        Write("Master.prism",
              R"(import Prism.Controls as U; export document Master { U.Text("Master") })");
        Write("owner-feedback-panel.prism",
              R"(import Prism.Controls as U; export document Default { U.Text("Feedback") })");
        Write("cover.png", module_test::PngBytes());

        launch::PackageFrontend preview;
        preview.application = "App";
        preview.provider = "app";
        preview.entry = "Preview.prism#Preview";
        preview.dependencies = {"Prism.Controls"};
        preview.sources.push_back({"app", launch::PackageSourceKind::Directory, "."});
        value.root = root;
        value.assets = root;
        value.manifest.app_id = "master-overlap-test";
        value.manifest.preview = preview;
        value.manifest.master = std::move(preview);
        value.manifest.master.entry = "Master.prism#Master";
    }

    ~Package()
    {
        std::filesystem::remove_all(root);
    }

    void Write(std::string_view path, const std::string &bytes)
    {
        std::ofstream output(root / path, std::ios::binary);
        output << bytes;
        assert(output.good());
    }
};

struct Events {
    std::vector<contracts::LaunchEvent> values;

    void Add(const contracts::LaunchEvent &event)
    {
        values.push_back(event);
    }

    std::size_t Count(contracts::LaunchMilestone milestone) const
    {
        return std::count_if(values.begin(), values.end(), [milestone](const auto &event) {
            return event.milestone == milestone;
        });
    }
};

sdk::HostConfig Config(const Package &package, Events &events,
                       const std::shared_ptr<runtime::SessionTaskBudget> &budget)
{
    sdk::HostConfig config;
    config.system_ui_root = package.root;
    config.task_budget = budget;
    config.install_limits.nodes_per_turn = 1;
    config.on_event = std::bind_front(&Events::Add, &events);
    return config;
}

struct Fixture {
    Package package;
    Events events;
    std::shared_ptr<runtime::SessionTaskBudget> budget = runtime::SessionTaskBudget::Create();
    sdk::AppHost app{Config(package, events, budget)};

    Fixture()
    {
        assert(app.PrepareFrontend());
        auto &host = Host();
        host.package = package.value;
        host.master_loader = std::make_unique<runtime::MasterLoadSession>(host.scheduler);
        host.frontend->impl_->config.app_id = package.value.manifest.app_id;
        // This CPU contract test installs a real Scene and images without a
        // Wayland worker. Native probes separately verify actual presentations.
        host.frontend->impl_->opened_once = true;
        host.frontend->impl_->platform_status.presentation_feedback = true;
        host.ui.preview_load = host.frontend->BeginUiLoad();
        host.preview_loader = std::make_unique<runtime::MasterLoadSession>(host.scheduler);
        assert(host.preview_loader->Submit(
                   {host.ui.preview_load,
                    sdk::PackageFrontendRequest(package.value, *package.value.manifest.preview,
                                                "fixture"),
                    package.root}) == runtime::LoadSubmitResult::Accepted);

        const auto deadline = std::chrono::steady_clock::now() + 5s;
        while (host.preview_loader && std::chrono::steady_clock::now() < deadline) {
            host.TakePreviewCompletion();
            if (host.preview_loader) {
                Wait(host.preview_loader->Fd());
            }
        }
        assert(!host.preview_loader && host.preview_completion &&
               host.preview_completion->prepared && !host.preview_completion->diagnostic);
    }

    sdk::AppHost::Impl &Host()
    {
        return *app.impl_;
    }

    static void Wait(int fd)
    {
        pollfd source{fd, POLLIN, 0};
        assert(poll(&source, 1, 2) >= 0);
    }

    void CommitPreview()
    {
        auto &host = Host();
        const auto deadline = std::chrono::steady_clock::now() + 5s;
        while (!host.preview_installed && std::chrono::steady_clock::now() < deadline) {
            host.install_advanced = false;
            assert(host.InstallPreview());
            if (!host.preview_installed) {
                Wait(host.frontend->ResourceCompletionFd());
            }
        }
        assert(host.preview_installed && !host.preview_completion);
        assert(host.startup.preview_installed_ns > 0 &&
               host.startup.master_queued_ns >= host.startup.preview_installed_ns);
        AssertLivePreview();
    }

    void AwaitPreparation(bool feedback = true)
    {
        auto &host = Host();
        const auto deadline = std::chrono::steady_clock::now() + 5s;
        auto &panel = host.shared_panels.at(static_cast<std::size_t>(sdk::SharedPanel::Feedback));
        while ((!host.master_completion || (feedback && panel.loader)) &&
               std::chrono::steady_clock::now() < deadline) {
            host.TakeMasterCompletion();
            host.TakeSharedPanels();
            Wait(host.master_loader->Fd());
        }
        assert(host.master_completion && (!feedback || !panel.loader));
    }

    void AssertLivePreview()
    {
        const auto &host = Host();
        assert(!host.failed && !host.ui.preview_submitted && !host.ui.preview_presented);
        assert(host.frontend->impl_->installed_ui == host.ui.preview_load);
        assert(host.frontend->GetUiPresentation(host.ui.preview_load).installed);
        assert(host.frontend->impl_->scene && host.frontend->impl_->scene_images.size() == 1);
        assert(events.Count(contracts::LaunchMilestone::Failed) == 0);
        assert(events.Count(contracts::LaunchMilestone::BackendReady) == 0);
    }

    void Close()
    {
        app.Close();
        assert(budget->Stats().leases == 0 && budget->Stats().retained_leases == 0);
    }
};

void CommittedPreviewStartsCpuWork()
{
    Fixture fixture;
    auto &host = fixture.Host();
    assert(host.StartMasterPreparation());
    assert(!host.ui.master_load.owner && !host.startup.master_queued_ns);

    assert(host.InstallPreview());
    assert(host.frontend->UiInstallPending() && !host.preview_installed);
    assert(!host.ui.master_load.owner && !host.startup.master_queued_ns);
    fixture.CommitPreview();
    assert(host.ui.master_load.owner && host.ui.master_load != host.ui.preview_load);
    assert(host.ui.master_load.generation == host.ui.preview_load.generation + 1);
    fixture.AwaitPreparation();
    assert(host.ui.master_prepared && host.master_completion->prepared);
    const auto &panel = host.shared_panels.at(static_cast<std::size_t>(sdk::SharedPanel::Feedback));
    assert(panel.prepared && !panel.installed);
    assert(host.InstallMaster());
    assert(!host.master_install_started && !host.ui.master_installed && !host.ui.deferred_started);
    fixture.AssertLivePreview();

    // Even a prepared Master and an open presentation gate must yield to the
    // caller's control FD before installation, module creation or UI mutation.
    int control[2];
    assert(pipe2(control, O_CLOEXEC | O_NONBLOCK) == 0);
    const char byte = 'x';
    assert(write(control[1], &byte, 1) == 1);
    pollfd source{control[0], POLLIN, 0};
    host.ui.preview_presented = true;
    assert(fixture.app.Pump(0, std::span(&source, 1)));
    assert(source.revents & POLLIN);
    assert(!host.master_install_started && !host.business && !host.prepared_business);
    close(control[0]);
    close(control[1]);

    fixture.Close();
    assert(host.ui.cancelled && !host.ui.master_installed && !host.ui.deferred_started);
}

enum class QueueFailure { Master, Feedback };

void RejectedQueueKeepsPreview(QueueFailure failure, bool cancel)
{
    Fixture fixture;
    auto &host = fixture.Host();
    if (failure == QueueFailure::Master) {
        host.master_loader->Stop();
    } else {
        host.config.system_ui_root = "relative-system-root";
    }
    fixture.CommitPreview();
    assert(host.master_preparation_failure && host.InstallMaster());
    fixture.AssertLivePreview();

    if (!cancel) {
        host.ui.preview_presented = true;
        assert(!host.InstallMaster());
        assert(host.failed && host.ui.failed &&
               fixture.events.Count(contracts::LaunchMilestone::Failed) == 1);
        assert(fixture.events.values.back().error == contracts::LaunchError::RuntimeFailed);
    }
    fixture.Close();
    assert(fixture.events.Count(contracts::LaunchMilestone::BackendReady) == 0);
    assert(fixture.events.Count(contracts::LaunchMilestone::Failed) == (cancel ? 0 : 1));
}

void RequestExceptionKeepsPreview(InjectedFailure failure)
{
    Fixture fixture;
    auto &host = fixture.Host();
    injected_failure = failure;
    fixture.CommitPreview();
    injected_failure = InjectedFailure::None;
    assert(host.master_preparation_failure && host.InstallMaster());
    fixture.AssertLivePreview();

    host.ui.preview_presented = true;
    assert(!host.InstallMaster());
    assert(fixture.events.Count(contracts::LaunchMilestone::Failed) == 1);
    const auto expected = failure == InjectedFailure::Launch
                              ? contracts::LaunchError::InvalidPackage
                              : contracts::LaunchError::RuntimeFailed;
    assert(fixture.events.values.back().error == expected);
    fixture.Close();
}

void AsyncFailureKeepsPreview(bool feedback)
{
    Fixture fixture;
    auto &host = fixture.Host();
    std::filesystem::remove(fixture.package.root /
                            (feedback ? "owner-feedback-panel.prism" : "Master.prism"));
    fixture.CommitPreview();
    fixture.AwaitPreparation();
    assert(host.InstallMaster());
    fixture.AssertLivePreview();

    host.ui.preview_presented = true;
    if (feedback) {
        auto &panel = host.shared_panels.at(static_cast<std::size_t>(sdk::SharedPanel::Feedback));
        assert(panel.diagnostic && !panel.prepared);
        // The normal Host reaches this installer only through InstallMaster's
        // presentation gate; no business module is needed for this error case.
        assert(!host.InstallSharedPanels());
    } else {
        assert(host.master_completion->diagnostic && !host.master_completion->prepared);
        assert(!host.InstallMaster());
    }
    assert(fixture.events.Count(contracts::LaunchMilestone::Failed) == 1);
    fixture.Close();
}

void MasterOnlyFailureIsImmediate()
{
    Fixture fixture;
    auto &host = fixture.Host();
    host.package->manifest.preview.reset();
    host.master_loader->Stop();
    assert(!host.StartMasterPreparation());
    assert(host.failed && !host.master_preparation_failure &&
           fixture.events.Count(contracts::LaunchMilestone::Failed) == 1);
    fixture.Close();
}
} // namespace

int main()
{
    CommittedPreviewStartsCpuWork();
    for (const auto failure : {QueueFailure::Master, QueueFailure::Feedback}) {
        RejectedQueueKeepsPreview(failure, false);
        RejectedQueueKeepsPreview(failure, true);
    }
    for (const auto failure :
         {InjectedFailure::Runtime, InjectedFailure::Load, InjectedFailure::Launch}) {
        RequestExceptionKeepsPreview(failure);
    }
    AsyncFailureKeepsPreview(false);
    AsyncFailureKeepsPreview(true);
    MasterOnlyFailureIsImmediate();
    std::cout << "Preview commit starts bounded Master preparation; presentation/control gates, "
                 "early failures and cancellation leases passed (11 cases)\n";
}
