#include "app_host_p.hpp"
#include "process_sandbox_p.hpp"

#include "prism/lumen/host_inspect.hpp"
#include "prism/svc/transport.hpp"

#include <cstdlib>
#include <iostream>

namespace prism::sdk {
using namespace host_detail;

namespace {
class UiWorkTurn {
public:
    explicit UiWorkTurn(ClientApplication &frontend) : frontend_(frontend)
    {
        frontend_.BeginUiWorkTurn();
    }

    ~UiWorkTurn()
    {
        frontend_.EndUiWorkTurn();
    }

private:
    ClientApplication &frontend_;
};

bool HasNetworkCapability(const launch::AppPackage &pkg) noexcept
{
    for (const auto &cap : pkg.manifest.capabilities) {
        if (cap == "net" || cap.starts_with("net.")) {
            return true;
        }
    }
    return false;
}
} // namespace

AppHost::AppHost(HostConfig config) : impl_(std::make_unique<Impl>(std::move(config)))
{
    impl_->owner = this;
}

AppHost::~AppHost()
{
    Close();
}

bool AppHost::PrepareFrontend()
{
    auto &self = *impl_;
    if (self.failed || self.bound_once || self.closed) {
        return false;
    }
    if (self.decorations && self.frontend) {
        self.decorations->DetachFrontend(*self.frontend);
    }
    self.decorations.reset();
    if (self.frontend) {
        return self.frontend->FrontendReady();
    }
    DurationTimer frontend_timer(self.startup.frontend_prepare_us);
    try {
        ClientConfig config;
        config.font_path = self.config.font_path;
        self.scheduler = std::make_shared<runtime::TaskScheduler>(self.config.task_budget,
                                                                  self.config.task_workers);
        config.task_scheduler = self.scheduler;
        config.install_limits = self.config.install_limits;
        self.frontend = std::make_unique<ClientApplication>(std::move(config));
        if (!self.frontend->FrontendReady()) {
            return self.Fail(contracts::LaunchError::RuntimeFailed, "Font initialization failed");
        }
        if (self.config.initial_theme) {
            std::string diagnostic;
            if (!self.frontend->ApplyTheme(*self.config.initial_theme, &diagnostic)) {
                return self.Fail(contracts::LaunchError::RuntimeFailed, std::move(diagnostic));
            }
        }
        return true;
    } catch (const std::exception &error) {
        return self.Fail(contracts::LaunchError::RuntimeFailed, error.what());
    }
}

bool AppHost::Assign(contracts::RequestId request, contracts::InstanceId instance)
{
    if (impl_->bound_once || impl_->failed || impl_->closed || !request.value || !instance.value) {
        return false;
    }
    impl_->config.request = request;
    impl_->config.instance = instance;
    return true;
}

void AppHost::DeliverLaunchEvent(const contracts::LaunchEvent &event)
{
    if (impl_->business) {
        impl_->business->Deliver(event);
    }
}

void AppHost::DeliverInstanceEvent(const contracts::InstanceUpdate &event)
{
    if (impl_->business) {
        impl_->business->Deliver(event);
    }
}

void AppHost::DeliverThemeEvent(const contracts::ThemeEvent &event)
{
    if (impl_->business) {
        impl_->business->Deliver(event);
    }
}

void AppHost::DeliverLayoutState(const contracts::LayoutStateEvent &event)
{
    if (impl_->business) {
        impl_->business->Deliver(event);
    }
}

void AppHost::DeliverLayoutControlResult(const contracts::LayoutControlResult &event)
{
    if (impl_->business) {
        impl_->business->Deliver(event);
    }
}

bool AppHost::ApplyTheme(const contracts::ThemeSnapshot &theme, std::string *diagnostic)
{
    try {
        contracts::ValidateTheme(theme);
        std::optional<contracts::ThemeSnapshot> prepared(theme);
        if (impl_->frontend && !impl_->frontend->ApplyTheme(theme, diagnostic)) {
            return false;
        }
        impl_->config.initial_theme.swap(prepared);
        if (impl_->decorations) {
            impl_->decorations->ApplyTheme(theme);
        }
        if (impl_->window_open && impl_->frontend && impl_->package &&
            impl_->package->manifest.layer) {
            impl_->frontend->UpdateLayerSurface(
                launch::ResolveLayerSurfaceConfig(*impl_->package->manifest.layer, theme));
        }
        if (diagnostic) {
            diagnostic->clear();
        }
        return true;
    } catch (const std::exception &error) {
        if (diagnostic) {
            *diagnostic = error.what();
        }
        return false;
    }
}

std::uint64_t AppHost::ThemeGeneration() const
{
    return impl_->config.initial_theme ? impl_->config.initial_theme->generation : 0;
}

bool AppHost::Impl::ApplySandbox(const launch::AppPackage &pkg,
                                 launch::SandboxPolicy granted_policy)
{
    if (sandbox_applied || !config.enforce_sandbox) {
        return true;
    }

    host::ProcessSandboxConfig sandbox_cfg;
    sandbox_cfg.package_root = pkg.root;
    sandbox_cfg.font_path = config.font_path;
    sandbox_cfg.prismd_socket = svc::ResolveDefaultSocketPath();
    sandbox_cfg.inspect_dir = lumen::ResolveHostInspectDir();
    sandbox_cfg.allow_network = granted_policy.allow_network && HasNetworkCapability(pkg);

    const char *runtime_dir = std::getenv("XDG_RUNTIME_DIR");
    const std::string display =
        !config.socket.empty()
            ? config.socket
            : (std::getenv("WAYLAND_DISPLAY") ? std::string(std::getenv("WAYLAND_DISPLAY"))
                                              : std::string{});
    if (runtime_dir && *runtime_dir && !display.empty()) {
        const std::filesystem::path disp_path(display);
        sandbox_cfg.wayland_socket =
            disp_path.is_absolute() ? disp_path : (std::filesystem::path(runtime_dir) / disp_path);
    }

    host::SandboxStatus sandbox_status{};
    std::string diag;
    if (!host::ApplyProcessSandbox(sandbox_cfg, &sandbox_status, &diag)) {
        return Fail(contracts::LaunchError::RuntimeFailed, "Sandbox enforcement failed: " + diag);
    }

    std::cout << "sandbox applied app=" << pkg.manifest.app_id
              << " ns=" << sandbox_status.namespace_active
              << " net_isolated=" << sandbox_status.net_isolated
              << " seccomp=" << sandbox_status.seccomp_active
              << " landlock=" << sandbox_status.landlock_active
              << " landlock_abi=" << sandbox_status.landlock_abi << std::endl;

    sandbox_applied = true;
    return true;
}

bool AppHost::Bind(const launch::AppPackage &package, bool deferred_presentation,
                   launch::SandboxPolicy granted_sandbox)
{
    auto &self = *impl_;
    if (self.bound_once || self.failed || self.closed || !self.config.request.value ||
        !self.config.instance.value) {
        return false;
    }
    self.startup.bind_ns = MonotonicNs();
    if (!PrepareFrontend()) {
        return false;
    }

    self.bound_once = true;
    self.deferred_presentation = deferred_presentation;
    self.package = package;
    self.startup_deadline = MonotonicNs() + 10000000000ULL;
    try {
        if (!self.config.initial_theme) {
            const auto initial =
                theme::LoadThemeFromRoots(theme::DefaultThemeSearchRoots(), "glass", 1);
            std::string diagnostic;
            if (!ApplyTheme(initial, &diagnostic)) {
                return self.Fail(contracts::LaunchError::RuntimeFailed, std::move(diagnostic));
            }
        }

        const auto &manifest = package.manifest;
        ClientConfig config{};
        config.socket = self.config.socket;
        config.app_id = manifest.app_id;
        config.title = manifest.name;
        config.font_path = self.config.font_path;
        config.width = manifest.width;
        config.height = manifest.height;
        config.assets_root = package.assets.string();
        config.gpu_resource_cache_bytes = self.config.gpu_resource_cache_bytes;
        config.task_scheduler = self.scheduler;
        config.install_limits = self.config.install_limits;
        if (manifest.layer) {
            config.layer_surface =
                launch::ResolveLayerSurfaceConfig(*manifest.layer, *self.config.initial_theme);
        }
        if (!self.frontend->ConfigureWindow(std::move(config))) {
            return self.Fail(contracts::LaunchError::RuntimeFailed,
                             "Frontend window configuration failed");
        }
        self.frontend->OnUiSubmitted(std::bind_front(&Impl::UiSubmitted, &self));

        if (package.manifest.lumen_ui) {
            self.lumen = std::make_unique<AppHostLumenController>();
            std::string diag;
            if (!self.lumen->LoadPackage(package, &diag)) {
                return self.Fail(contracts::LaunchError::InvalidPackage, std::move(diag));
            }
            if (package.manifest.lumen_ui->decoration_entry) {
                self.decorations = std::make_unique<AppHostDecorationController>();
                if (!self.decorations->LoadPackage(package, &diag)) {
                    return self.Fail(contracts::LaunchError::InvalidPackage, std::move(diag));
                }
            }

            self.Event(contracts::LaunchMilestone::RuntimeReady);

            self.inspect_server = std::make_unique<AppHostInspectServer>();
            self.inspect_server->Start(self.config.instance.value, manifest.app_id);

            // Lock process sandbox BEFORE spawning business work threads or dlopen'ing the .so
            // so even module static constructors and submit_work threads inherit the jail.
            if (!self.ApplySandbox(package, granted_sandbox)) {
                return false;
            }

            if (!package.module.empty()) {
                self.PrepareBusiness();
                self.lumen->AttachSession(*self.prepared_business, package);
                if (!self.StartBusiness()) {
                    return false;
                }
            }

            const auto load = self.frontend->BeginUiLoad();
            self.ui.master_load = load;
            if (!self.frontend->OpenBlueprint(load, self.lumen->BuildBlueprint(), &diag)) {
                return self.Fail(contracts::LaunchError::RuntimeFailed, std::move(diag));
            }

            self.window_open = true;
            if (self.decorations) {
                self.decorations->AttachFrontend(*self.frontend, self.business.get());
            }
            self.ui.master_prepared = true;
            self.ui.master_installed = true;
            self.master_install_started = true;
            self.Observe();
            return true;
        }

        if (!self.ApplySandbox(package, granted_sandbox)) {
            return false;
        }

        self.master_loader = std::make_unique<runtime::MasterLoadSession>(self.scheduler);

        // Master-only packages use the same completion/installation pipeline.
        // Bind does not read or parse their UI, and Pump can wait on control FDs
        // before a Wayland window has been created.
        if (!package.manifest.preview) {
            return self.StartMasterPreparation();
        }

        self.ui.preview_load = self.frontend->BeginUiLoad();
        self.preview_loader = std::make_unique<runtime::MasterLoadSession>(self.scheduler);
        const auto result = self.preview_loader->Submit(
            {self.ui.preview_load, PackageFrontendRequest(package, *manifest.preview, "preview"),
             package.root});
        if (result != runtime::LoadSubmitResult::Accepted) {
            return self.Fail(contracts::LaunchError::InvalidPackage,
                             "Cannot queue Preview preparation");
        }
        return true;
    } catch (const runtime::LoadFailure &error) {
        return self.Fail(contracts::LaunchError::RuntimeFailed,
                         UiFailureDetail(error.Diagnostic()));
    } catch (const launch::LaunchFailure &error) {
        return self.Fail(error.Code(), error.what());
    } catch (const std::exception &error) {
        return self.Fail(contracts::LaunchError::RuntimeFailed, error.what());
    }
}

bool AppHost::Pump(int timeout, std::span<pollfd> wake_fds)
{
    auto &self = *impl_;
    self.install_advanced = false;
    self.business_work_dispatched = false;
    self.business_progress = false;
    for (auto &fd : wake_fds) {
        fd.revents = 0;
    }
    if (!self.package || self.failed || self.closed) {
        return false;
    }
    PumpProcessingTimer processing_timer(self.startup, *self.frontend, self.wait_stats);
    try {
        UiWorkTurn work_turn(*self.frontend);
        self.frontend->PollImageResources();
        self.TakePreviewCompletion();
        self.TakeMasterCompletion();
        self.TakeRegionCompletions();
        self.Observe();
        if (!wake_fds.empty()) {
            if (poll(wake_fds.data(), wake_fds.size(), 0) < 0 && errno != EINTR) {
                return self.Fail(contracts::LaunchError::RuntimeFailed,
                                 "Caller control readiness check failed");
            }
            if (CallerInputReady(wake_fds)) {
                return true;
            }
        }
        if (!self.InstallPreview() || !self.InstallMaster()) {
            return false;
        }
        self.InstallRegions();

        self.DrainLaunches();
        self.DispatchBusinessWork();

        if (self.business) {
            self.business->PumpServices();
            self.business->Tick(MonotonicNs());
        }

        if (self.lumen && self.lumen->HasPendingUpdate() && self.window_open) {
            std::string diag;
            if (!self.lumen->FlushPendingBlueprint(*self.frontend, &diag)) {
                return self.Fail(contracts::LaunchError::RuntimeFailed, std::move(diag));
            }
        }
        if (self.decorations && self.window_open) {
            self.decorations->Pump(MonotonicNs());
        }
        self.AdvanceCloseDecision();
        if (self.failed) {
            return false;
        }

        const auto now = MonotonicNs();
        int wait = self.business ? self.business->TimeoutMs(now, timeout) : timeout;
        if (self.inspect_server) {
            wait = self.inspect_server->TimeoutMs(now, wait);
        }
        if (self.decorations && self.window_open) {
            wait = self.decorations->TimeoutMs(now, wait);
        }
        if (self.business_progress || self.frontend->UiInstallNeedsWork() ||
            self.RegionsNeedWork() || (self.lumen && self.lumen->HasPendingUpdate())) {
            wait = 0;
        }
        if (!(self.deferred_presentation ? self.ui.master_submitted : self.ui.master_presented) ||
            !self.ready) {
            wait = host::Timeout(now, self.startup_deadline, wait);
        }

        std::vector<pollfd> descriptors(wake_fds.begin(), wake_fds.end());
        for (auto &fd : descriptors) {
            fd.revents = 0;
        }
        if (self.master_loader) {
            descriptors.push_back({self.master_loader->Fd(), POLLIN, 0});
        }

        if (self.business && self.business->ServiceFd() >= 0) {
            descriptors.push_back({self.business->ServiceFd(), POLLIN, 0});
        }
        const std::size_t inspect_fd_offset = self.inspect_server
                                                  ? self.inspect_server->AppendPollFds(descriptors)
                                                  : descriptors.size();
        if (self.preview_loader) {
            descriptors.push_back({self.preview_loader->Fd(), POLLIN, 0});
        }
        if (self.business && self.business->WorkCompletionFd() >= 0) {
            descriptors.push_back({self.business->WorkCompletionFd(), POLLIN, 0});
        }
        if (!self.window_open) {
            descriptors.push_back({self.frontend->ResourceCompletionFd(), POLLIN, 0});
        }
        if (self.launches && self.launches->Connected()) {
            descriptors.push_back(
                {self.launches->Fd(),
                 static_cast<short>(POLLIN | (self.launches->WantsWrite() ? POLLOUT : 0)), 0});
            if (self.launches->HasCompleteFrame()) {
                wait = 0;
            }
        }

        if (self.window_open) {
            if (!self.frontend->Pump(wait, descriptors)) {
                if (self.frontend->IsCloseRequested()) {
                    return false;
                }
                return self.Fail(contracts::LaunchError::RuntimeFailed,
                                 "Wayland/render connection failed");
            }
        } else {
            const int result = runtime::PollWithStats(descriptors, wait, self.wait_stats);
            const int poll_error = errno;
            if (result < 0 && poll_error != EINTR) {
                return self.Fail(contracts::LaunchError::RuntimeFailed,
                                 "Master/control completion wait failed");
            }
        }
        for (std::size_t i = 0; i < wake_fds.size(); ++i) {
            wake_fds[i].revents = descriptors[i].revents;
        }

        if (self.failed) {
            return false;
        }
        self.frontend->PollImageResources();
        self.TakePreviewCompletion();
        self.TakeMasterCompletion();
        self.TakeRegionCompletions();
        self.Observe();
        // The caller owns these descriptors and consumes control/theme/stop
        // messages only after Pump returns. Never install a completed Master
        // ahead of those messages, and never drain a caller FD here.
        if (CallerInputReady(wake_fds)) {
            return true;
        }
        self.DrainLaunches();
        if (!self.InstallPreview() || !self.InstallMaster()) {
            return false;
        }
        self.InstallRegions();
        self.DispatchBusinessWork();

        if (self.business) {
            self.business->Tick(MonotonicNs());
        }
        if (self.lumen && self.inspect_server) {
            self.inspect_server->Pump(MonotonicNs(), descriptors, inspect_fd_offset, *self.lumen,
                                      self.business.get(), !self.failed && !self.closed);
        }
        if (self.lumen && self.lumen->HasPendingUpdate() && self.window_open && !self.failed &&
            !self.closed) {
            std::string diag;
            if (!self.lumen->FlushPendingBlueprint(*self.frontend, &diag)) {
                return self.Fail(contracts::LaunchError::RuntimeFailed, std::move(diag));
            }
        }
        if (self.decorations && self.window_open && !self.failed && !self.closed) {
            self.decorations->Pump(MonotonicNs());
        }
        self.AdvanceCloseDecision();
        if (self.failed) {
            return false;
        }
        self.Observe();

        if ((!(self.deferred_presentation ? self.ui.master_submitted : self.ui.master_presented) ||
             !self.ready) &&
            MonotonicNs() >= self.startup_deadline) {
            return self.Fail(contracts::LaunchError::Timeout,
                             "Master presentation/backend startup timeout");
        }
        return true;
    } catch (const runtime::LoadFailure &error) {
        return self.Fail(contracts::LaunchError::RuntimeFailed,
                         UiFailureDetail(error.Diagnostic()));
    } catch (const launch::LaunchFailure &error) {
        return self.Fail(error.Code(), error.what());
    } catch (const std::exception &error) {
        return self.Fail(contracts::LaunchError::RuntimeFailed, error.what());
    }
}

bool AppHost::IsCloseRequested() const
{
    return impl_->frontend && impl_->frontend->IsCloseRequested();
}

HostUiState AppHost::GetUiState() const
{
    return impl_->ui;
}

void AppHost::Close()
{
    auto &self = *impl_;
    if (self.closed) {
        return;
    }
    self.closed = true;
    self.ui.cancelled = self.ui.master_load.owner && !self.ui.master_presented && !self.failed;

    if (self.decorations && self.frontend) {
        self.decorations->DetachFrontend(*self.frontend);
    }
    self.decorations.reset();
    if (self.frontend) {
        self.frontend->CancelUiLoad();
        self.frontend->OnUiSubmitted({});
        self.frontend->OnAction({});
        self.frontend->OnHover({});
        self.frontend->OnTextEdit({});
        self.frontend->OnControlValue({});
        self.frontend->OnCloseRequested({});
        self.frontend->OnGesture({});
    }
    if (self.business) {
        self.business->Disconnected();
        self.business->StopWork();
    }
    self.ui.business_work_pending = false;
    self.ui.business_work_completion_ready = false;
    if (self.preview_loader) {
        self.preview_loader->Stop();
    }
    self.preview_completion.reset();
    self.preview_loader.reset();
    if (self.master_loader) {
        self.master_loader->Stop();
    }
    self.master_completion.reset();
    self.master_preparation_failure.reset();
    self.master_loader.reset();
    self.inspect_server.reset();
    self.business.reset();
    self.prepared_business.reset();
    self.launches.reset();
    self.frontend.reset();
    self.installed_plan.reset();
    self.bindings.clear();
    self.mounted_bindings.clear();
    self.pending_regions.clear();
    self.installing_regions.clear();
    self.installed_regions.clear();
    self.rejected_regions.clear();
    self.region_diagnostics.clear();
    self.scheduler.reset();
    self.package.reset();
}
} // namespace prism::sdk
