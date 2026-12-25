#include "prism/contracts/app_service.h"
#include "prism/host/event_wait.hpp"
#include "service_p.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <filesystem>
#include <poll.h>
#include <stdexcept>
#include <string_view>
#include <sys/wait.h>
#include <unistd.h>

namespace prism::launcher {
using detail::Now;
using detail::Require;

namespace {

constexpr std::array<std::string_view, 5> kAlwaysDeniedWorkerCapabilities = {{
    PRISM_SVC_CAP_FS_GRANT_MINT,
    PRISM_SVC_CAP_SERVICE_REGISTER_SYSTEM,
    PRISM_SVC_CAP_SHORTCUTS_COMPOSITOR,
    PRISM_SVC_CAP_BROKER_REGISTER_WORKER,
    PRISM_SVC_CAP_BROKER_SET_CONTEXT,
}};

constexpr std::array<std::string_view, 14> kSystemPackageOnlyCapabilities = {{
    PRISM_SVC_CAP_SHELL_HOST,
    PRISM_SVC_CAP_SHELL_PROVIDE,
    PRISM_SVC_CAP_SHORTCUTS_SYSTEM,
    PRISM_SVC_CAP_SHORTCUTS_MANAGE,
    PRISM_SVC_CAP_SYSTEM_SETTINGS_WRITE,
    PRISM_SVC_CAP_APPS_LAUNCH,
    PRISM_SVC_CAP_DIALOG_SYSTEM,
    PRISM_SVC_CAP_NOTIFY_SYSTEM,
    PRISM_SVC_CAP_AUDIO_CONTROL,
    PRISM_SVC_CAP_WM_LAYER_SURFACE,
    PRISM_SVC_CAP_WM_LAYOUT_CONTROL,
    PRISM_SVC_CAP_WM_WORKSPACE_CONTROL,
    PRISM_SVC_CAP_PRESETS_WRITE,
    PRISM_SVC_CAP_PRESETS_RECOMMEND,
}};

bool ContainsCapability(std::span<const std::string_view> list, std::string_view cap) noexcept
{
    return std::find(list.begin(), list.end(), cap) != list.end();
}

bool IsInsideDirectory(const std::filesystem::path &candidate,
                       const std::filesystem::path &root) noexcept
{
    if (root.empty() || candidate.empty()) {
        return false;
    }
    auto root_it = root.begin();
    auto pkg_it = candidate.begin();
    for (; root_it != root.end(); ++root_it, ++pkg_it) {
        if (pkg_it == candidate.end() || *pkg_it != *root_it) {
            return false;
        }
    }
    return true;
}

launch::AppTrustDomain ResolveAppTrustDomain(const launch::AppPackage &package,
                                             const std::filesystem::path &apps_root)
{
    std::error_code ec;
    const auto canon_pkg = std::filesystem::canonical(package.root, ec);
    if (ec || canon_pkg.empty()) {
        return launch::AppTrustDomain::UserPackage;
    }
    const auto canon_sys = std::filesystem::canonical("/usr/share/prism/apps", ec);
    if (!ec && IsInsideDirectory(canon_pkg, canon_sys)) {
        return launch::AppTrustDomain::SystemPackage;
    }
    const auto canon_root = std::filesystem::canonical(apps_root, ec);
    if (!ec && IsInsideDirectory(canon_pkg, canon_root)) {
        return launch::AppTrustDomain::SystemPackage;
    }
    return launch::AppTrustDomain::UserPackage;
}

std::vector<std::string> FilterGrantedCapabilities(launch::AppTrustDomain domain,
                                                   const std::vector<std::string> &requested)
{
    std::vector<std::string> granted;
    granted.reserve(requested.size());
    for (const auto &cap : requested) {
        if (ContainsCapability(kAlwaysDeniedWorkerCapabilities, cap)) {
            continue;
        }
        if (domain != launch::AppTrustDomain::SystemPackage &&
            ContainsCapability(kSystemPackageOnlyCapabilities, cap)) {
            continue;
        }
        if (std::find(granted.begin(), granted.end(), cap) == granted.end()) {
            granted.push_back(cap);
        }
    }
    return granted;
}

launch::SandboxPolicy ResolveSandboxPolicy(const std::vector<std::string> &granted_caps) noexcept
{
    launch::SandboxPolicy policy{};
    policy.allow_network = std::find(granted_caps.begin(), granted_caps.end(),
                                     PRISM_SVC_CAP_NET_HTTP) != granted_caps.end();
    return policy;
}

} // namespace

std::vector<std::string>
Service::Impl::FilterCapabilitiesForPackage(const launch::AppPackage &package) const
{
    const auto domain = ResolveAppTrustDomain(package, config.apps_root);
    return FilterGrantedCapabilities(domain, package.manifest.capabilities);
}

std::uint32_t
Service::Impl::ResolveWmCapabilities(const std::vector<std::string> &granted_caps) const noexcept
{
    std::uint32_t mask = 0U;
    for (const auto &cap : granted_caps) {
        if (cap == PRISM_SVC_CAP_WM_LAYER_SURFACE) {
            mask |= static_cast<std::uint32_t>(contracts::WmCapabilityFlags::LayerSurface);
        } else if (cap == PRISM_SVC_CAP_WM_LAYOUT_CONTROL) {
            mask |= static_cast<std::uint32_t>(contracts::WmCapabilityFlags::LayoutControl);
        } else if (cap == PRISM_SVC_CAP_WM_WORKSPACE_CONTROL) {
            mask |= static_cast<std::uint32_t>(contracts::WmCapabilityFlags::WorkspaceControl);
        }
    }
    return mask;
}

void Service::Impl::SendWorkerBind(Worker &worker, Job &job)
{
    launch::SandboxPolicy granted_policy{};
    try {
        const auto package = launch::LoadRegisteredPackage(config.apps_root, job.request.app_id);
        const auto granted_caps = FilterCapabilitiesForPackage(package);
        granted_policy = ResolveSandboxPolicy(granted_caps);
        (void)authority.RegisterWorker(worker.pid, package.manifest.app_id, granted_caps);
    } catch (const std::exception &error) {
        Fail(job, LaunchError::InvalidPackage, error.what());
        return;
    }

    job.bound_sent = true;
    if (!worker.stream->Queue(launch::EncodeWorker(
            launch::WorkerBind{job.request, job.instance, false, granted_policy}))) {
        Fail(job, LaunchError::RuntimeFailed, "Worker bind failed");
    }
}

void Service::Impl::Maintain()
{
    const auto now = Now();
    if (theme_transaction && now >= theme_transaction->deadline) {
        RollbackTheme("Theme installation timed out");
    }

    for (auto &[id, job] : jobs) {
        if (!job->state.Terminal() && !job->state.Activated() &&
            (!job->state.FirstPresented() || !job->state.BackendReady()) &&
            now - job->created >= config.startup_timeout_ms * 1000000ULL) {
            Fail(*job, LaunchError::Timeout,
                 "Worker allocation/presentation/backend watchdog expired");
        }
    }

    for (auto &[pid, worker] : workers) {
        if (worker.phase == Worker::Phase::Finishing && now >= worker.finish_at) {
            StopWorker(worker);
        }
        if (worker.phase == Worker::Phase::Preparing &&
            now - worker.created >= config.startup_timeout_ms * 1000000ULL) {
            StopWorker(worker);
        }
        if (worker.closed_at && now - worker.closed_at >= 250000000ULL) {
            if (worker.job && !jobs.at(worker.job)->state.Terminal()) {
                Fail(*jobs.at(worker.job), LaunchError::RuntimeFailed,
                     "Worker control connection lost");
            }
            StopWorker(worker);
        }
        if (worker.phase == Worker::Phase::Stopping && worker.kill_at && now >= worker.kill_at) {
            kill(pid, SIGKILL);
            worker.kill_at = 0; // Consumed; SIGCHLD wakes reaping.
        }
    }

    if (!theme_transaction && theme_ready) {

        for (auto &[id, job] : jobs) {
            if (job->alias || !job->registered || job->bound_sent || job->state.Terminal()) {
                continue;
            }
            auto found = workers.find(job->state.Pid());
            if (found == workers.end()) {
                continue;
            }
            auto &worker = found->second;
            if (worker.theme_generation != theme.generation ||
                worker.phase != Worker::Phase::Assigned) {
                continue;
            }
            SendWorkerBind(worker, *job);
        }
    }

    for (auto &[id, job] : jobs) {
        if (!job->alias || job->state.Terminal() || job->state.Activated()) {
            continue;
        }
        auto target = jobs.find(job->alias);
        if (target == jobs.end() || target->second->state.Terminal() ||
            target->second->phase == detail::InstancePhase::Retiring ||
            target->second->phase == detail::InstancePhase::Exited) {
            const bool startup_failed = target != jobs.end() &&
                                        !target->second->state.FirstPresented() &&
                                        target->second->state.Error() != LaunchError::None &&
                                        target->second->state.Error() != LaunchError::Cancelled &&
                                        target->second->state.Error() != LaunchError::SessionEnded;
            const LaunchError err =
                startup_failed ? target->second->state.Error() : LaunchError::RuntimeFailed;
            ResolveLostActivationTarget(*job, startup_failed, err, "Activation target ended");
            continue;
        }
        auto &original = *target->second;
        if (original.phase == detail::InstancePhase::Active && original.mapped &&
            original.state.Pid() && !job->pending_activation_tx) {
            const auto tx = next_activation_tx++;
            Require(tx != 0U, "Activation transaction ID space exhausted");
            pending_activations.emplace(tx, detail::PendingActivation{id, original.instance,
                                                                      original.state.Pid(),
                                                                      original.wm_capabilities});
            job->pending_activation_tx = tx;
            SendControl(launch::ControlType::Activate, original, tx);
        }
    }

    for (auto &[id, job] : jobs) {
        if (!job->alias && !job->state.Terminal() && !job->state.Pid() && theme_ready &&
            !theme_transaction && (!control || session)) {
            auto idle = std::find_if(workers.begin(), workers.end(), [&](const auto &item) {
                return item.second.phase == Worker::Phase::Idle &&
                       item.second.theme_generation == theme.generation &&
                       !item.second.stream->Closed();
            });
            if (idle == workers.end()) {
                break;
            }
            auto &worker = idle->second;
            worker.phase = Worker::Phase::Assigned;
            worker.job = id;
            LaunchEvent assigned{job->request.request,
                                 job->instance,
                                 static_cast<unsigned>(worker.pid),
                                 LaunchMilestone::WorkerAssigned,
                                 LaunchError::None,
                                 0,
                                 {}};
            Require(job->state.Apply(assigned), "Internal worker assignment state error");
            job->history.push_back(assigned);
            Deliver(job->owner, assigned);
            if (control) {
                job->grant_sent = true;
                SendControl(launch::ControlType::Grant, *job);
            } else {
                SendWorkerBind(worker, *job);
            }
        }
    }

    unsigned waiting = 0, unbound = 0;

    for (const auto &[id, job] : jobs) {
        if (!job->alias && !job->state.Terminal() && !job->state.Pid()) {
            ++waiting;
        }
    }
    for (const auto &[pid, worker] : workers) {
        if (worker.phase == Worker::Phase::Idle || worker.phase == Worker::Phase::Preparing) {
            ++unbound;
        }
    }

    const auto wanted = std::max(config.pool_size, waiting);
    for (auto it = workers.rbegin(); it != workers.rend() && unbound > wanted; ++it) {
        auto &worker = it->second;
        if (worker.phase == Worker::Phase::Idle || worker.phase == Worker::Phase::Preparing) {
            StopWorker(worker);
            --unbound;
        }
    }
    if (!shutting_down && now >= retry_at && unbound < wanted &&
        workers.size() < config.max_workers) {
        if (!Spawn()) {
            retry_at = now + 1000000000ULL;
        }
    }

    for (auto it = clients.begin(); it != clients.end();) {
        if (it->second.stream->Closed()) {
            it = clients.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = jobs.begin(); it != jobs.end();) {
        // Keep session autostart identities until session shutdown, and retain
        // WM-granted jobs until WM acknowledges Revoked on the FIFO control stream
        // so late WM events always validate cleanly.
        const auto &job = *it->second;
        const bool wm_settled = !control || (!job.grant_sent || job.wm_revoked);
        const bool retired_alias = job.alias && job.state.Activated() && !Find(job.owner);
        const bool retired_terminal =
            !job.autostart_session && wm_settled && job.state.Terminal() &&
            (!job.state.Pid() || job.state.ExitCode()) && !Find(job.owner);
        if (retired_alias || retired_terminal) {
            it = jobs.erase(it);
        } else {
            ++it;
        }
    }
}

void Service::Impl::Flush()
{
    if (control) {
        control->Flush();
    }
    for (auto &[id, endpoint] : clients) {
        endpoint.stream->Flush();
    }

    for (auto &[pid, worker] : workers) {
        worker.stream->Flush();
    }
}

int Service::Impl::WaitTimeout() const
{
    const auto now = Now();
    std::optional<std::uint64_t> deadline;
    if (control && !theme_ready) {
        host::Earlier(deadline, host::After(opened_at, 10000000000ULL));
    }
    if (theme_transaction) {
        host::Earlier(deadline, theme_transaction->deadline);
    }

    for (const auto &[id, endpoint] : clients) {
        if (endpoint.stream->HasCompleteFrame()) {
            return 0;
        }
        if (endpoint.partial_since) {
            host::Earlier(deadline, host::After(endpoint.partial_since, 5000000000ULL));
        }
    }
    if (control && control->HasCompleteFrame()) {
        return 0;
    }

    for (const auto &[id, job] : jobs) {
        if (!job->state.Terminal() && !job->state.Activated() &&
            (!job->state.FirstPresented() || !job->state.BackendReady())) {
            host::Earlier(deadline,
                          host::After(job->created, config.startup_timeout_ms * 1000000ULL));
        }
    }

    unsigned waiting{}, unbound{};

    for (const auto &[id, job] : jobs) {
        if (!job->alias && !job->state.Terminal() && !job->state.Pid()) {
            ++waiting;
        }
    }
    for (const auto &[pid, worker] : workers) {
        if (worker.stream->HasCompleteFrame()) {
            return 0;
        }
        if (worker.phase == Worker::Phase::Idle || worker.phase == Worker::Phase::Preparing) {
            ++unbound;
        }
        if (worker.phase == Worker::Phase::Preparing) {
            host::Earlier(deadline,
                          host::After(worker.created, config.startup_timeout_ms * 1000000ULL));
        }
        if (worker.phase == Worker::Phase::Finishing) {
            host::Earlier(deadline, worker.finish_at);
        }
        if (worker.closed_at && worker.phase != Worker::Phase::Stopping) {
            host::Earlier(deadline, host::After(worker.closed_at, 250000000ULL));
        }
        if (worker.phase == Worker::Phase::Stopping && worker.kill_at) {
            host::Earlier(deadline, worker.kill_at);
        }
    }
    if (unbound < std::max(config.pool_size, waiting) && workers.size() < config.max_workers) {
        host::Earlier(deadline, retry_at);
    }

    // Only legacy direct callers without a signal source need a reaping
    // fallback. The production executable always supplies its self-pipe.
    return host::Timeout(now, deadline, signal_fd < 0 ? 1000 : -1);
}

void Service::Impl::Shutdown()
{
    if (shutting_down) {
        return;
    }
    shutting_down = true;

    for (auto &[id, job] : jobs) {
        Fail(*job, LaunchError::SessionEnded, "Launcher session ended");
    }

    for (auto &[pid, worker] : workers) {
        StopWorker(worker);
    }

    const auto deadline = Now() + 2000000000ULL;
    while (!workers.empty() && Now() < deadline) {

        for (auto &[pid, worker] : workers) {
            ReadWorker(worker);
            if (worker.kill_at && Now() >= worker.kill_at) {
                kill(pid, SIGKILL);
                worker.kill_at = 0;
            }
        }
        Reap();
        Flush();
        if (workers.empty()) {
            break;
        }
        std::optional<std::uint64_t> next = deadline;
        std::vector<pollfd> wait;
        if (signal_fd >= 0) {
            wait.push_back({signal_fd, POLLIN, 0});
        }
        for (const auto &[pid, worker] : workers) {
            if (worker.kill_at) {
                host::Earlier(next, worker.kill_at);
            }
            if (!worker.stream->Closed()) {
                wait.push_back(
                    {worker.stream->Fd(),
                     static_cast<short>(POLLIN | (worker.stream->WantsWrite() ? POLLOUT : 0)), 0});
            }
        }
        const auto result =
            poll(wait.data(), wait.size(), host::Timeout(Now(), next, signal_fd < 0 ? 1000 : -1));
        if (result < 0 && errno != EINTR) {
            break;
        }
        if (signal_fd >= 0 && !wait.empty() && wait.front().revents) {
            host::Drain(signal_fd);
        }
    }

    for (auto &[pid, worker] : workers) {
        kill(pid, SIGKILL);
        while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {
        }
        if (load_budget) {
            load_budget->DropProcess(pid);
        }
    }
    workers.clear();
    Flush();
}

int Service::Impl::Run(const volatile std::sig_atomic_t &stopping, int wake_fd)
{
    signal_fd = wake_fd;
    authority.SetLaunchHandler(std::bind_front(&Service::Impl::QueueBusLaunch, this));
    Open();
    while (!stopping && !control_failed) {
        (void)authority.EnsureServiceRegistered();
        authority.Pump();
        ReadControl();
        if (control && !theme_ready && Now() - opened_at >= 10000000000ULL) {
            control_failed = true;
        }
        Accept();
        for (auto &[id, endpoint] : clients) {
            ReadClient(id, endpoint);
        }

        for (auto &[pid, worker] : workers) {
            ReadWorker(worker);
        }
        Reap();
        Maintain();
        Flush();
        if (stopping || control_failed) {
            break;
        }

        std::vector<pollfd> descriptors{{listener, POLLIN, 0}};
        if (signal_fd >= 0) {
            descriptors.push_back({signal_fd, POLLIN, 0});
        }
        if (control && !control->Closed()) {
            descriptors.push_back(
                {control->Fd(), static_cast<short>(POLLIN | (control->WantsWrite() ? POLLOUT : 0)),
                 0});
        }
        if (const int auth_fd = authority.Fd(); auth_fd >= 0) {
            descriptors.push_back(
                {auth_fd, static_cast<short>(POLLIN | (authority.HasPendingWrite() ? POLLOUT : 0)),
                 0});
        }

        for (const auto &[id, endpoint] : clients) {
            if (!endpoint.stream->Closed()) {
                descriptors.push_back(
                    {endpoint.stream->Fd(),
                     static_cast<short>(POLLIN | (endpoint.stream->WantsWrite() ? POLLOUT : 0)),
                     0});
            }
        }
        for (const auto &[pid, worker] : workers) {
            if (!worker.stream->Closed()) {
                descriptors.push_back(
                    {worker.stream->Fd(),
                     static_cast<short>(POLLIN | (worker.stream->WantsWrite() ? POLLOUT : 0)), 0});
            }
        }

        const int result = poll(descriptors.data(), descriptors.size(), WaitTimeout());
        if (result < 0 && errno != EINTR) {
            throw std::runtime_error("Launcher event wait failed");
        }
        if (signal_fd >= 0 && descriptors[1].revents) {
            host::Drain(signal_fd);
        }
    }
    Shutdown();
    return control_failed ? 1 : 0;
}

} // namespace prism::launcher
