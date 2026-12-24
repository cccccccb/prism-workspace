#include "prism/theme/compiler.hpp"
#include "prism/theme/motion_compiler.hpp"
#include "service_p.hpp"
#include <array>
#include <iostream>
#include <stdexcept>
#include <utility>

namespace prism::launcher {
using detail::Now;
using detail::Require;

namespace {
constexpr std::string_view kMotionFollowTheme = "theme";

bool SameBspGaps(const ThemeSnapshot &a, const ThemeSnapshot &b) noexcept
{
    constexpr std::array<std::string_view, 2> kGapTokens = {"outer_gap", "inner_gap"};
    for (const auto token : kGapTokens) {
        if (contracts::ThemeNumberValue(a, token).value_or(0.0) !=
            contracts::ThemeNumberValue(b, token).value_or(0.0)) {
            return false;
        }
    }
    return true;
}

bool SameThemeAppearance(const ThemeSnapshot &a, const ThemeSnapshot &b) noexcept
{
    return a.id == b.id && a.color_scheme == b.color_scheme && a.polarity == b.polarity &&
           a.contrast == b.contrast && a.icon_theme == b.icon_theme && a.numbers == b.numbers &&
           a.colors == b.colors && a.strings == b.strings && a.gradients == b.gradients &&
           a.materials == b.materials && a.normal == b.normal && a.focused == b.focused &&
           a.fullscreen == b.fullscreen && a.motion == b.motion;
}
} // namespace

ThemeEvent Service::Impl::ThemeResult(std::uint64_t request, ThemeStatus status,
                                      std::string detail) const
{
    return {request,
            committed_theme.generation,
            status,
            committed_theme.id,
            committed_theme.name,
            std::move(detail),
            committed_theme.color_scheme,
            committed_theme.motion.id,
            committed_motion_override};
}

void Service::Impl::DeliverTheme(Owner owner, const ThemeEvent &event)
{
    if (auto *endpoint = Find(owner)) {
        if (event.request) {
            endpoint->theme_requests[event.request] = event;
        }
        endpoint->stream->Queue(owner.worker ? launch::EncodeWorker(event)
                                             : launch::EncodeMessage(event));
    }
}

void Service::Impl::SendWmShellSpecUpdates()
{
    if (!control || !session) {
        return;
    }
    for (auto &[id, job] : jobs) {
        (void)id;
        if (!job || job->alias || !job->shell_manifest || job->state.Terminal() ||
            !job->state.Pid()) {
            continue;
        }
        const auto next_spec = launch::ResolveShellSurfaceSpec(*job->shell_manifest, theme);
        if (next_spec == job->shell) {
            continue;
        }
        job->shell = next_spec;
        SendControl(launch::ControlType::UpdateShellSpec, *job);
    }
}

void Service::Impl::SendWmTheme()
{
    if (!control || !session) {
        return;
    }
    SendWmShellSpecUpdates();
    launch::ControlMessage m;
    m.type = launch::ControlType::InstallTheme;
    m.permit.session = session;
    m.theme = theme;
    if (!control->Queue(launch::EncodeControl(m))) {
        control_failed = true;
    }
}

void Service::Impl::SendWorkerTheme(Worker &worker)
{
    if (worker.phase == Worker::Phase::Stopping || worker.phase == Worker::Phase::Finishing ||
        !worker.frontend_ready || worker.stream->Closed()) {
        return;
    }
    if (theme_transaction) {
        theme_transaction->pending.insert(worker.pid);
    }
    if (!worker.stream->Queue(launch::EncodeWorker(theme))) {
        StopWorker(worker);
    }
}

void Service::Impl::PublishThemeToHosts()
{
    auto event = ThemeResult(0, ThemeStatus::Current);
    for (auto &[pid, worker] : workers) {
        if (worker.phase == Worker::Phase::Assigned && !worker.stream->Closed()) {
            worker.stream->Queue(launch::EncodeWorker(event));
        }
    }
}

void Service::Impl::FinishTheme()
{
    if (!theme_transaction || theme_transaction->wm_pending ||
        !theme_transaction->pending.empty()) {
        return;
    }

    auto t = std::move(*theme_transaction);
    theme_transaction.reset();
    committed_theme = theme;
    committed_motion_override = motion_override;

    DeliverTheme(t.owner,
                 ThemeResult(t.request, t.rollback ? ThemeStatus::Rejected : ThemeStatus::Applied,
                             t.detail));
    PublishThemeToHosts();
    std::cout << "theme applied id=" << theme.id << " scheme=" << theme.color_scheme
              << " motion=" << theme.motion.id << " generation=" << theme.generation
              << " rollback=" << t.rollback << std::endl;
}

void Service::Impl::RollbackTheme(std::string detail)
{
    if (!theme_transaction) {
        control_failed = true;
        return;
    }

    auto &t = *theme_transaction;
    if (t.rollback) {
        std::cerr << "Theme rollback failed: " << detail << std::endl;
        control_failed = true;
        return;
    }

    t.rollback = true;
    t.detail = std::move(detail);
    t.deadline = Now() + 5000000000ULL;
    t.pending.clear();
    t.wm_pending = control != nullptr;
    const auto next = theme.generation + 1;
    Require(next, "Theme generation exhausted");
    theme = t.previous;
    theme.generation = next;
    motion_override = t.previous_motion_override;

    SendWmTheme();
    for (auto &[pid, worker] : workers) {
        SendWorkerTheme(worker);
    }
    FinishTheme();
}

void Service::Impl::ThemeAck(Worker &worker, const ThemeApplied &ack)
{
    Require(worker.frontend_ready && ack.generation <= theme.generation,
            "Unexpected worker theme ACK");
    if (ack.generation != theme.generation) {
        return; // An older in-flight candidate can finish during rollback.
    }
    if (!ack.success) {
        if (theme_transaction) {
            RollbackTheme("Host rejected theme: " + ack.detail);
        } else {
            throw std::runtime_error("Host rejected initial theme: " + ack.detail);
        }
        return;
    }

    worker.theme_generation = ack.generation;
    if (worker.phase == Worker::Phase::Preparing) {
        worker.phase = Worker::Phase::Idle;
    }
    if (theme_transaction) {
        theme_transaction->pending.erase(worker.pid);
        FinishTheme();
    }
}

void Service::Impl::SelectTheme(Owner owner, const ThemeRequest &request)
{
    auto *endpoint = Find(owner);
    if (!endpoint) {
        return;
    }

    Require(!endpoint->requests.contains(request.request) &&
                endpoint->subscription != request.request,
            "Theme request ID reused");
    const detail::ThemeRequestKey request_key{request.id, request.color_scheme, request.motion_id};
    if (auto identity = endpoint->theme_ids.find(request.request);
        identity != endpoint->theme_ids.end()) {
        Require(identity->second == request_key,
                "Theme replay ID refers to another appearance request");
        if (auto prior = endpoint->theme_requests.find(request.request);
            prior != endpoint->theme_requests.end()) {
            DeliverTheme(owner, prior->second);
        }
        return;
    }

    if (endpoint->theme_requests.size() >= 256) {
        endpoint->theme_ids.erase(endpoint->theme_requests.begin()->first);
        endpoint->theme_requests.erase(endpoint->theme_requests.begin());
    }
    endpoint->theme_ids.emplace(request.request, request_key);
    if (request.id.empty() && request.color_scheme.empty() && request.motion_id.empty()) {
        DeliverTheme(owner, ThemeResult(request.request, ThemeStatus::Current));
        return;
    }
    if (shutting_down || theme_transaction || !theme_ready) {
        DeliverTheme(owner,
                     ThemeResult(request.request, ThemeStatus::Rejected, "Theme service is busy"));
        return;
    }

    std::string next_motion_override = committed_motion_override;
    if (!request.motion_id.empty()) {
        next_motion_override =
            request.motion_id == kMotionFollowTheme ? std::string{} : request.motion_id;
    }

    ThemeSnapshot candidate;
    try {
        const auto roots = prism::theme::DefaultThemeSearchRoots(config.themes_root);
        candidate = prism::theme::LoadThemeFromRoots(
            roots, request.id.empty() ? committed_theme.id : request.id, theme.generation + 1,
            request.color_scheme.empty() ? committed_theme.color_scheme : request.color_scheme);
        if (!next_motion_override.empty()) {
            const auto motion_roots = prism::theme::DefaultMotionSearchRoots(
                prism::theme::SiblingMotionsRoot(config.themes_root));
            candidate.motion =
                prism::theme::LoadMotionFromRoots(motion_roots, next_motion_override);
            contracts::ValidateTheme(candidate);
        }
    } catch (const std::exception &e) {
        DeliverTheme(owner, ThemeResult(request.request, ThemeStatus::Rejected, e.what()));
        return;
    }

    bool shell_geometry_same = SameBspGaps(candidate, committed_theme);
    if (shell_geometry_same) {
        for (const auto &[id, job] : jobs) {
            (void)id;
            if (!job || job->alias || !job->shell_manifest || job->state.Terminal()) {
                continue;
            }
            if (launch::ResolveShellSurfaceSpec(*job->shell_manifest, candidate) !=
                launch::ResolveShellSurfaceSpec(*job->shell_manifest, committed_theme)) {
                shell_geometry_same = false;
                break;
            }
        }
    }
    if (!shell_geometry_same) {
        DeliverTheme(
            owner,
            ThemeResult(
                request.request, ThemeStatus::Rejected,
                "Live Shell/BSP geometry changes require a configure-aware theme transaction"));
        return;
    }
    if (SameThemeAppearance(candidate, committed_theme)) {
        committed_motion_override = next_motion_override;
        motion_override = next_motion_override;
        DeliverTheme(owner, ThemeResult(request.request, ThemeStatus::Applied));
        return;
    }

    ThemeTransaction t;
    t.owner = owner;
    t.request = request.request;
    t.previous = committed_theme;
    t.previous_motion_override = committed_motion_override;
    t.deadline = Now() + 5000000000ULL;
    t.wm_pending = control != nullptr;
    theme_transaction = std::move(t);
    theme = std::move(candidate);
    motion_override = std::move(next_motion_override);

    SendWmTheme();
    for (auto &[pid, worker] : workers) {
        SendWorkerTheme(worker);
    }
    FinishTheme();
}

} // namespace prism::launcher
