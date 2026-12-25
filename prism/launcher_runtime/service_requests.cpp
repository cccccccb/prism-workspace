#include "service_p.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace prism::launcher {
using detail::Now;
using detail::Require;

namespace {
constexpr std::size_t kMaxAutostartFileBytes = 65536;

struct AutostartEntry {
    std::string app_id;
    bool is_private{false};
};

bool ParseAutostartFile(const std::filesystem::path &path, AutostartEntry &out)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    std::string text(kMaxAutostartFileBytes + 1U, '\0');
    in.read(text.data(), static_cast<std::streamsize>(text.size()));
    if (in.bad() || static_cast<std::size_t>(in.gcount()) > kMaxAutostartFileBytes) {
        return false;
    }
    text.resize(static_cast<std::size_t>(in.gcount()));
    const auto json = nlohmann::json::parse(text);
    if (!json.is_object() || !json.contains("app_id") || !json.at("app_id").is_string()) {
        return false;
    }
    out.app_id = json.at("app_id").get<std::string>();
    if (!launch::ValidAppId(out.app_id)) {
        return false;
    }
    if (json.contains("private")) {
        if (!json.at("private").is_boolean()) {
            return false;
        }
        out.is_private = json.at("private").get<bool>();
    }
    return true;
}

bool IsInsideDirectory(const std::filesystem::path &candidate,
                       const std::filesystem::path &root) noexcept
{
    auto r = root.begin();
    auto c = candidate.begin();
    for (; r != root.end(); ++r, ++c) {
        if (c == candidate.end() || *c != *r) {
            return false;
        }
    }
    return true;
}
} // namespace

void Service::Impl::Deliver(Owner owner, LaunchEvent event)
{
    auto *endpoint = Find(owner);
    if (!endpoint || endpoint->stream->Closed()) {
        return;
    }

    event.request = {owner.request};
    auto frame = owner.worker ? launch::EncodeWorker(launch::WorkerReply{event})
                              : launch::EncodeMessage(event);
    endpoint->stream->Queue(frame);
}

bool Service::Impl::Event(Job &job, LaunchMilestone milestone, LaunchError error,
                          std::string detail, int exit_code)
{
    LaunchEvent event{job.request.request, job.instance,     job.state.Pid(), milestone, error,
                      exit_code,           std::move(detail)};
    if (!job.state.Apply(event)) {
        return false;
    }

    if (job.state.Terminal()) {
        job.phase = detail::InstancePhase::Exited;
    }
    job.history.push_back(event);
    Deliver(job.owner, event);
    return true;
}

void Service::Impl::DeliverUpdate(Owner owner, InstanceUpdate update)
{
    auto *endpoint = Find(owner);
    if (!endpoint || endpoint->stream->Closed()) {
        return;
    }

    update.request = {endpoint->subscription};
    endpoint->stream->Queue(owner.worker ? launch::EncodeWorker(update)
                                         : launch::EncodeMessage(update));
}

void Service::Impl::Subscribe(Owner owner, InstanceSubscribe request)
{
    auto *endpoint = Find(owner);
    if (!endpoint) {
        return;
    }
    if (endpoint->subscription || endpoint->requests.contains(request.request.value) ||
        endpoint->theme_ids.contains(request.request.value)) {
        endpoint->stream->Close();
        return;
    }

    endpoint->subscription = request.request.value;
    DeliverUpdate(owner, {{}, {}, 0, InstanceChange::Reset, {}});
    for (const auto &[id, job] : jobs) {
        if (!job->alias && !job->hidden && job->mapped &&
            job->phase == detail::InstancePhase::Active && !job->state.Terminal()) {
            DeliverUpdate(owner, {{},
                                  job->instance,
                                  job->state.Pid(),
                                  InstanceChange::Running,
                                  job->request.app_id});
        }
    }
    DeliverUpdate(owner, {{}, {}, 0, InstanceChange::SnapshotDone, {}});
}

std::uint64_t Service::Impl::FindActivatableJob(std::string_view app_id,
                                                std::uint64_t exclude_job) const noexcept
{
    std::uint64_t starting_candidate = 0U;
    for (const auto &[id, job] : jobs) {
        if (id == exclude_job || job->alias || job->hidden || job->request.app_id != app_id ||
            job->state.Terminal()) {
            continue;
        }
        if (job->phase == detail::InstancePhase::Active) {
            return id;
        }
        if (job->phase == detail::InstancePhase::Starting && starting_candidate == 0U) {
            starting_candidate = id;
        }
    }
    return starting_candidate;
}

void Service::Impl::ResolveLostActivationTarget(Job &job, bool target_startup_failed,
                                                LaunchError error, std::string detail)
{
    if (!job.alias || job.state.Terminal() || job.state.Activated()) {
        return;
    }
    job.alias = 0U;
    job.pending_activation_tx = 0U;
    if (target_startup_failed) {
        Fail(job, error, std::move(detail));
        return;
    }
    if (!shutting_down && job.request.mode == LaunchMode::ActivateOrCreate && !job.fallback_used) {
        job.fallback_used = true;
        if (control) {
            if (const auto other =
                    FindActivatableJob(job.request.app_id, job.request.request.value);
                other != 0U) {
                job.alias = other;
                return;
            }
        }
        job.instance = {job.request.request.value};
        job.phase = detail::InstancePhase::Starting;
        return;
    }
    Fail(job, LaunchError::RuntimeFailed,
         detail.empty() ? "Activation target ended" : std::move(detail));
}

void Service::Impl::NotifyAliasesTargetLost(std::uint64_t target_job_id, bool target_startup_failed,
                                            LaunchError error, const std::string &detail)
{
    for (auto &[id, alias] : jobs) {
        (void)id;
        if (alias->alias == target_job_id && !alias->state.Terminal() &&
            !alias->state.Activated()) {
            ResolveLostActivationTarget(*alias, target_startup_failed, error, detail);
        }
    }
}

void Service::Impl::RetireJob(Job &job)
{
    if (job.alias || job.phase == detail::InstancePhase::Retiring ||
        job.phase == detail::InstancePhase::Exited) {
        return;
    }
    job.phase = detail::InstancePhase::Retiring;
    WindowChanged(job, false);
    NotifyAliasesTargetLost(job.request.request.value, false, LaunchError::RuntimeFailed,
                            "Activation target retiring");
}

std::uint64_t Service::Impl::EnqueueLaunchJob(LaunchRequest source, Owner owner,
                                              std::uint64_t activation_target,
                                              std::uint32_t wm_capabilities, bool hidden,
                                              std::string target_workspace,
                                              std::uint32_t target_slot_id,
                                              std::string target_preset_id)
{
    const auto id = next_job++;
    Require(id != 0U, "Instance ID space exhausted");
    source.request = {id};
    const InstanceId initial_instance = activation_target ? InstanceId{} : InstanceId{id};
    auto job = std::make_unique<Job>(initial_instance, std::move(source), owner);
    job->alias = activation_target;
    job->wm_capabilities = wm_capabilities;
    job->hidden = hidden;
    job->target_workspace = std::move(target_workspace);
    job->target_preset_id = std::move(target_preset_id);
    job->target_slot_id = target_slot_id;
    Event(*job, LaunchMilestone::Accepted);
    jobs.emplace(id, std::move(job));
    return id;
}

void Service::Impl::WindowChanged(Job &job, bool mapped)
{
    if (mapped && (job.phase == detail::InstancePhase::Retiring ||
                   job.phase == detail::InstancePhase::Exited || job.state.Terminal())) {
        return;
    }
    if (job.mapped == mapped) {
        return;
    }
    job.mapped = mapped;
    if (!job.alias) {
        if (mapped && job.phase == detail::InstancePhase::Starting) {
            job.phase = detail::InstancePhase::Active;
        }
    }
    if (!job.alias && !job.hidden) {
        InstanceUpdate update{{},
                              job.instance,
                              job.state.Pid(),
                              mapped ? InstanceChange::Running : InstanceChange::Stopped,
                              job.request.app_id};
        for (const auto &[id, endpoint] : clients) {
            if (endpoint.subscription) {
                DeliverUpdate({false, id, 0}, update);
            }
        }
        for (const auto &[pid, worker] : workers) {
            if (worker.subscription) {
                DeliverUpdate({true, static_cast<unsigned>(pid), 0}, update);
            }
        }
    }
    if (!mapped && !job.alias && !job.hidden && job.phase == detail::InstancePhase::Active) {
        RetireJob(job);
    }
}

void Service::Impl::Fail(Job &job, LaunchError error, std::string detail)
{
    const bool was_starting = !job.alias && job.phase == detail::InstancePhase::Starting;
    job.pending_activation_tx = 0U;
    if (!job.state.Terminal()) {
        Event(job, LaunchMilestone::Failed, error, detail);
    }
    job.phase = detail::InstancePhase::Exited;
    if (job.alias) {
        return; // An activation request never owns the existing worker.
    }
    const bool startup_failed =
        was_starting && error != LaunchError::Cancelled && error != LaunchError::SessionEnded;
    NotifyAliasesTargetLost(job.request.request.value, startup_failed, error, detail);
    if (job.state.Pid()) {
        RevokeWm(job);
    }
    if (auto pid = job.state.Pid()) {
        auto worker = workers.find(pid);
        if (worker != workers.end() && worker->second.job == job.request.request.value) {
            StopWorker(worker->second);
        }
    }
    AutostartUnavailable(job);
}

void Service::Impl::BootstrapAutostart()
{
    std::error_code ec;
    std::filesystem::path dir = config.autostart_dir;
    if (dir.empty() || !std::filesystem::exists(dir, ec)) {
        dir = "/usr/share/prism/session/autostart.d";
    }
    const auto canon_dir = std::filesystem::canonical(dir, ec);
    if (ec || !std::filesystem::is_directory(canon_dir, ec)) {
        return;
    }

    std::vector<std::filesystem::path> files;
    for (const auto &entry : std::filesystem::directory_iterator(canon_dir, ec)) {
        if (ec) {
            break;
        }
        if (entry.path().extension() != ".json") {
            continue;
        }
        const auto canon_file = std::filesystem::canonical(entry.path(), ec);
        if (ec || !IsInsideDirectory(canon_file, canon_dir) ||
            !std::filesystem::is_regular_file(canon_file, ec)) {
            continue;
        }
        files.push_back(canon_file);
    }
    std::sort(files.begin(), files.end());

    for (const auto &file : files) {
        try {
            AutostartEntry entry;
            if (!ParseAutostartFile(file, entry)) {
                std::cerr << "launcher autostart skipped invalid file=" << file << std::endl;
                continue;
            }
            if (entry.is_private) {
                private_apps.insert(entry.app_id);
            }
            const auto package = launch::LoadRegisteredPackage(config.apps_root, entry.app_id);
            const auto granted_caps = FilterCapabilitiesForPackage(package);

            const auto id = next_job++;
            auto job = std::make_unique<Job>(
                InstanceId{id}, LaunchRequest{{id}, entry.app_id, LaunchMode::NewInstance},
                Owner{});
            job->wm_capabilities = ResolveWmCapabilities(granted_caps);
            job->hidden = package.manifest.hidden;
            job->autostart_session = true;
            Event(*job, LaunchMilestone::Accepted);
            jobs.emplace(id, std::move(job));
        } catch (const std::exception &err) {
            std::cerr << "launcher autostart skipped file=" << file << " detail=" << err.what()
                      << std::endl;
        }
    }
}

void Service::Impl::Request(Owner owner, LaunchRequest source)
{
    auto *endpoint = Find(owner);
    if (!endpoint) {
        return;
    }

    owner.request = source.request.value;
    if (owner.request == endpoint->subscription || endpoint->theme_ids.contains(owner.request) ||
        (theme_transaction && theme_transaction->request == owner.request &&
         theme_transaction->owner.worker == owner.worker &&
         theme_transaction->owner.endpoint == owner.endpoint)) {
        endpoint->stream->Close();
        return;
    }
    if (shutting_down) {
        Deliver(owner, {source.request,
                        {},
                        0,
                        LaunchMilestone::Failed,
                        LaunchError::SessionEnded,
                        0,
                        "Launcher session is stopping"});
        return;
    }

    if (auto prior = endpoint->requests.find(owner.request); prior != endpoint->requests.end()) {
        auto found = jobs.find(prior->second);
        if (found == jobs.end() || found->second->request.app_id != source.app_id ||
            found->second->request.mode != source.mode) {
            endpoint->stream->Close();
            return;
        }
        for (auto event : found->second->history) {
            Deliver(owner, event);
        }
        return;
    }
    if (endpoint->requests.size() >= 256 || jobs.size() >= 4096) {
        endpoint->stream->Close();
        return;
    }

    unsigned waiting = 0;
    for (const auto &[id, job] : jobs) {
        if (!job->alias && !job->state.Terminal() && !job->state.Pid()) {
            ++waiting;
        }
    }
    if (waiting >= 64) {
        Deliver(owner, {source.request,
                        {},
                        0,
                        LaunchMilestone::Failed,
                        LaunchError::NoWorker,
                        0,
                        "Pending launch queue is full"});
        return;
    }

    std::uint64_t activation_target = 0;
    std::uint32_t wm_capabilities = 0;
    bool hidden = false;
    try {
        if (private_apps.contains(source.app_id)) {
            throw launch::LaunchFailure(LaunchError::InvalidRequest,
                                        "Private session applications cannot be launched manually");
        }
        const auto package = launch::LoadRegisteredPackage(config.apps_root, source.app_id);
        wm_capabilities = ResolveWmCapabilities(FilterCapabilitiesForPackage(package));
        hidden = package.manifest.hidden;
        if (source.mode == LaunchMode::ActivateOrCreate) {
            if (const auto target = FindActivatableJob(source.app_id); target != 0U) {
                if (!control) {
                    throw launch::LaunchFailure(LaunchError::InvalidRequest,
                                                "Existing instance activation requires a "
                                                "trusted WM control channel; use NewInstance");
                }
                activation_target = target;
            }
        }
    } catch (const launch::LaunchFailure &error) {
        Deliver(owner,
                {source.request, {}, 0, LaunchMilestone::Failed, error.Code(), 0, error.what()});
        return;
    } catch (const std::exception &) {
        Deliver(owner, {source.request,
                        {},
                        0,
                        LaunchMilestone::Failed,
                        LaunchError::InvalidPackage,
                        0,
                        "Cannot resolve application package"});
        return;
    }

    const auto id =
        EnqueueLaunchJob(std::move(source), owner, activation_target, wm_capabilities, hidden);
    endpoint->requests[owner.request] = id;
}

bool Service::Impl::QueueBusLaunch(std::string_view app_id, std::uint64_t &out_job_id,
                                   svc::Status &out_status, std::string &out_error)
{
    out_job_id = 0U;
    if (shutting_down) {
        out_status = svc::Status::Unavailable;
        out_error = "Launcher session is stopping";
        return false;
    }
    if (app_id.empty()) {
        out_status = svc::Status::InvalidArgument;
        out_error = "Application ID is required";
        return false;
    }
    if (jobs.size() >= 4096U) {
        out_status = svc::Status::Busy;
        out_error = "Launcher job limit reached";
        return false;
    }

    unsigned waiting = 0U;
    for (const auto &[id, job] : jobs) {
        (void)id;
        if (!job->alias && !job->state.Terminal() && !job->state.Pid()) {
            ++waiting;
        }
    }
    if (waiting >= 64U) {
        out_status = svc::Status::Busy;
        out_error = "Pending launch queue is full";
        return false;
    }

    std::uint64_t activation_target = 0U;
    std::uint32_t wm_capabilities = 0U;
    bool hidden = false;
    try {
        if (private_apps.contains(std::string(app_id))) {
            out_status = svc::Status::PermissionDenied;
            out_error = "Private session applications cannot be launched manually";
            return false;
        }
        const auto package = launch::LoadRegisteredPackage(config.apps_root, std::string(app_id));
        wm_capabilities = ResolveWmCapabilities(FilterCapabilitiesForPackage(package));
        hidden = package.manifest.hidden;
        if (control) {
            activation_target = FindActivatableJob(app_id);
        }
    } catch (const launch::LaunchFailure &error) {
        out_status = svc::Status::NotFound;
        out_error = error.what();
        return false;
    } catch (const std::exception &) {
        out_status = svc::Status::NotFound;
        out_error = "Cannot resolve application package";
        return false;
    }

    LaunchRequest source{
        {},
        std::string(app_id),
        control ? LaunchMode::ActivateOrCreate : LaunchMode::NewInstance,
    };
    out_job_id =
        EnqueueLaunchJob(std::move(source), Owner{}, activation_target, wm_capabilities, hidden);
    out_status = svc::Status::Ok;
    return true;
}

void Service::Impl::Cancel(Owner owner, LaunchCancel cancel)
{
    auto *endpoint = Find(owner);
    if (!endpoint) {
        return;
    }

    owner.request = cancel.request.value;
    const auto found = endpoint->requests.find(owner.request);
    if (found == endpoint->requests.end()) {
        Deliver(owner, {cancel.request,
                        {},
                        0,
                        LaunchMilestone::Failed,
                        LaunchError::InvalidRequest,
                        0,
                        "Unknown cancellation target"});
        return;
    }

    auto &job = *jobs.at(found->second);
    if (job.state.Activated()) {
        for (auto event : job.history) {
            Deliver(owner, event);
        }
        return;
    }
    if (!job.state.Terminal()) {
        Fail(job, LaunchError::Cancelled, "Cancelled by request owner");
    } else {
        for (auto event : job.history) {
            Deliver(owner, event);
        }
    }
}

void Service::Impl::ReadClient(std::uint64_t id, Endpoint &endpoint)
{
    try {
        for (auto &frame : endpoint.stream->Receive()) {
            const auto message = launch::DecodeMessage(frame);
            if (const auto *request = std::get_if<LaunchRequest>(&message)) {
                Request({false, id, 0}, *request);
            } else if (const auto *cancel = std::get_if<LaunchCancel>(&message)) {
                Cancel({false, id, 0}, *cancel);
            } else if (const auto *subscribe = std::get_if<InstanceSubscribe>(&message)) {
                Subscribe({false, id, 0}, *subscribe);
            } else if (const auto *theme = std::get_if<ThemeRequest>(&message)) {
                SelectTheme({false, id, 0}, *theme);
            } else {
                endpoint.stream->Close();
            }
            if (endpoint.stream->Closed()) {
                break;
            }
        }

        if (endpoint.stream->HasPartialFrame() && !endpoint.stream->HasCompleteFrame()) {
            if (!endpoint.partial_since) {
                endpoint.partial_since = Now();
            }
            if (Now() - endpoint.partial_since > 5000000000ULL) {
                endpoint.stream->Close();
            }
        } else {
            endpoint.partial_since = 0;
        }
    } catch (...) {
        endpoint.stream->Close();
    }
}

} // namespace prism::launcher
