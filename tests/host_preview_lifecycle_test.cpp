#include "app_host_p.hpp"
#include "client_application_p.hpp"
#include "fixtures/png_bytes.hpp"
#include <cassert>
#include <chrono>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <semaphore>
#include <sys/timerfd.h>

using namespace prism;
using namespace std::chrono_literals;

namespace {
struct Package {
    std::filesystem::path root;

    Package()
    {
        auto pattern = (std::filesystem::temp_directory_path() / "prism-preview-XXXXXX").string();
        assert(mkdtemp(pattern.data()));
        root = pattern;
        Write("Preview.prism", R"(import Prism.Controls as U;
import resource "./cover.png" as Art;
export document Preview { U.VStack { U.Text("Preview") U.Image(Art).width(40).height(40) } })");
        Write("cover.png", module_test::PngBytes());
    }

    ~Package()
    {
        std::filesystem::remove_all(root);
    }

    void Write(std::string_view path, const std::string &bytes)
    {
        std::ofstream out(root / path, std::ios::binary);
        out << bytes;
        assert(out.good());
    }

    runtime::MasterLoadRequest Request(runtime::UiLoadId load, bool invalid = false) const
    {
        runtime::FrontendTaskRequest frontend;
        frontend.id = 1;
        frontend.sources.providers.push_back(runtime::FrontendDirectorySource{{"app"}, root});
        frontend.sources.package_root = root;
        frontend.frontend.application = {{"App"}, {"app"}, "", {{"Prism.Controls"}}};
        frontend.frontend.entry = {"preview", invalid ? "Missing.prism" : "Preview.prism#Preview"};
        frontend.frontend.kind = runtime::FrontendKind::View;
        frontend.limits = runtime::SmallFrontendTaskLimits();
        return {load, std::move(frontend), root};
    }
};

struct EmptyOutput : runtime::TaskOutput {
    std::uint64_t RetainedBytes() const noexcept override
    {
        return 1;
    }
};

struct HeldWork {
    std::binary_semaphore entered{0}, release{0};

    std::shared_ptr<const runtime::TaskOutput> Run(std::stop_token)
    {
        entered.release();
        release.acquire();
        return std::make_shared<const EmptyOutput>();
    }
};

void AwaitPreview(sdk::AppHost::Impl &host)
{
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (host.preview_loader && std::chrono::steady_clock::now() < deadline) {
        host.TakePreviewCompletion();
        if (host.preview_loader) {
            pollfd source{host.preview_loader->Fd(), POLLIN, 0};
            assert(poll(&source, 1, 10) >= 0);
        }
    }
    assert(!host.preview_loader);
}

void PublishedLifetime(bool cancel_install)
{
    Package package;
    auto budget = runtime::SessionTaskBudget::Create();
    sdk::HostConfig config;
    config.task_budget = budget;
    sdk::AppHost app(config);
    assert(app.PrepareFrontend());
    auto &host = *app.impl_;
    host.ui.preview_load = host.frontend->BeginUiLoad();
    host.preview_loader = std::make_unique<runtime::MasterLoadSession>(host.scheduler);
    const int preview_fd = host.preview_loader->Fd();
    assert(host.preview_loader->Submit(package.Request(host.ui.preview_load)) ==
           runtime::LoadSubmitResult::Accepted);

    HeldWork held;
    auto master = host.scheduler->OpenChannel();
    assert(master->Submit(
               {1, runtime::TaskPriority::Critical, 1, std::bind_front(&HeldWork::Run, &held)}) ==
           runtime::TaskSubmitResult::Accepted);
    assert(held.entered.try_acquire_for(5s));
    AwaitPreview(host);
    assert(fcntl(preview_fd, F_GETFD) == -1 && errno == EBADF);
    assert(host.preview_completion && host.preview_completion->prepared &&
           !host.preview_completion->diagnostic);
    assert(budget->Stats().retained_leases > 0 && host.scheduler->Stats().active == 1);

    // Consume capacity notifications from the finished Preview. With only the
    // held Master left, poll must wait for the borrowed control timer.
    assert(!master->TakeCompletion());
    const int timer = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    assert(timer >= 0);
    const itimerspec interval{{0, 0}, {0, 5000000}};
    assert(timerfd_settime(timer, 0, &interval, nullptr) == 0);
    pollfd sources[]{{master->Fd(), POLLIN, 0}, {timer, POLLIN, 0}};
    assert(poll(sources, 2, 1000) == 1);
    assert(!sources[0].revents && (sources[1].revents & POLLIN));
    std::uint64_t ticks{};
    assert(read(timer, &ticks, sizeof(ticks)) == sizeof(ticks) && ticks > 0);
    close(timer);

    held.release.release();
    pollfd ready{master->Fd(), POLLIN, 0};
    assert(poll(&ready, 1, 5000) == 1);
    auto result = master->TakeCompletion();
    assert(result && result->output && !result->error);
    result.reset();
    master->Stop();
    master.reset();

    // The preparation owns resource bytes after the compiler/channel and the
    // source files disappear. Staged install must retain the output in turn.
    std::filesystem::remove_all(package.root);
    auto &frontend = *host.frontend;
    frontend.impl_->config.app_id = "preview-lifecycle-fixture";
    frontend.impl_->opened_once = true;
    runtime::LoadDiagnostic diagnostic;
    assert(frontend.StartPreparedInstall(host.ui.preview_load, *host.preview_completion->prepared,
                                         &diagnostic));
    host.preview_completion.reset();
    assert(budget->Stats().retained_leases > 0);
    if (cancel_install) {
        frontend.CancelUiLoad();
        assert(!frontend.impl_->install);
    } else {
        const auto deadline = std::chrono::steady_clock::now() + 5s;
        auto state = runtime::UiInstallState::Pending;
        while (state == runtime::UiInstallState::Pending &&
               std::chrono::steady_clock::now() < deadline) {
            state = frontend.AdvanceUiInstall({}, &diagnostic);
            if (state == runtime::UiInstallState::Pending) {
                pollfd resource{frontend.ResourceCompletionFd(), POLLIN, 0};
                assert(poll(&resource, 1, 2) >= 0);
            }
        }
        assert(state == runtime::UiInstallState::Committed && diagnostic.message.empty());
        assert(frontend.impl_->scene_images.size() == 1);
    }
    app.Close();
    assert(budget->Stats().leases == 0);
}

enum class Terminal { Failure, Stale, Cancelled, FailedHost };

void TerminalCompletion(Terminal terminal)
{
    Package package;
    auto budget = runtime::SessionTaskBudget::Create();
    sdk::HostConfig config;
    config.task_budget = budget;
    sdk::AppHost app(config);
    assert(app.PrepareFrontend());
    auto &host = *app.impl_;
    host.ui.preview_load = host.frontend->BeginUiLoad();
    host.preview_loader = std::make_unique<runtime::MasterLoadSession>(host.scheduler);
    const auto load = host.ui.preview_load;
    const int fd = host.preview_loader->Fd();
    assert(host.preview_loader->Submit(package.Request(load, terminal == Terminal::Failure)) ==
           runtime::LoadSubmitResult::Accepted);
    if (terminal == Terminal::Stale) {
        host.ui.preview_load = host.frontend->BeginUiLoad();
    } else if (terminal == Terminal::Cancelled) {
        host.preview_loader->Cancel(load);
    } else if (terminal == Terminal::FailedHost) {
        host.failed = true;
    }
    AwaitPreview(host);
    assert(fcntl(fd, F_GETFD) == -1 && errno == EBADF);
    if (terminal == Terminal::Stale || terminal == Terminal::FailedHost) {
        assert(!host.preview_completion);
    } else {
        assert(host.preview_completion && host.preview_completion->diagnostic &&
               !host.preview_completion->prepared);
        assert(host.preview_completion->load == load);
        if (terminal == Terminal::Cancelled) {
            assert(host.preview_completion->diagnostic->stage == runtime::LoadStage::Cancelled);
        }
    }
    app.Close();
    assert(budget->Stats().leases == 0);
}
} // namespace

int main()
{
    PublishedLifetime(false);
    PublishedLifetime(true);
    for (const auto terminal :
         {Terminal::Failure, Terminal::Stale, Terminal::Cancelled, Terminal::FailedHost}) {
        TerminalCompletion(terminal);
    }
    std::cout << "Preview channel retirement, publication/install leases, Master/control wakes "
                 "and terminal results passed (6 cases)\n";
}
