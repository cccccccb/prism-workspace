#include "prism/contracts/paint_content.hpp"
#include "prism/runtime/render_command.hpp"

#include "client_application_frame_build_p.hpp"
#include "client_application_p.hpp"

#include <limits>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace prism::sdk {

namespace {

std::vector<contracts::ResolvedSurfaceAnchor>
ResolveBoundSurfaceAnchors(const runtime::Scene &scene,
                           std::span<const contracts::SurfaceAnchorBinding> bindings)
{
    std::vector<contracts::ResolvedSurfaceAnchor> resolved;
    if (bindings.empty()) {
        return resolved;
    }

    const auto exported = scene.SurfaceAnchors();
    if (exported.empty()) {
        return resolved;
    }

    std::unordered_map<std::string_view, const contracts::SurfaceAnchorExport *> by_key;
    by_key.reserve(exported.size());
    for (const auto &item : exported) {
        by_key.emplace(item.key, &item);
    }

    resolved.reserve(std::min(bindings.size(), contracts::kMaxSurfaceAnchors));
    for (const auto &binding : bindings) {
        if (resolved.size() >= contracts::kMaxSurfaceAnchors) {
            break;
        }
        const auto found = by_key.find(binding.key);
        if (found == by_key.end() || !found->second) {
            continue;
        }
        contracts::ResolvedSurfaceAnchor out{
            binding.target_kind,
            binding.target_id,
            found->second->bounds,
            found->second->corner_radius,
        };
        if (contracts::IsValidResolvedSurfaceAnchor(out)) {
            resolved.push_back(out);
        }
    }
    return resolved;
}

} // namespace

void ClientFrameCoordinator::PushPreparedFrameCommand(ClientRenderBridge &bridge,
                                                      runtime::PreparedFrameCommand command)
{
    if (bridge.render_commands.TryPushLatest(runtime::RenderCommand(std::move(command)),
                                             runtime::ReplacePreparedFrameTail) ==
        runtime::QueuePushResult::Accepted) {
        return;
    }

    bridge.terminal.Fail(runtime::TerminalReason::CommandQueueFailure);
    throw std::runtime_error("Prepared frame command queue unavailable");
}

bool ClientFrameCoordinator::ComputeNeedsPixels(const ClientApplication::Impl &app,
                                                contracts::BufferSize size, double scale) noexcept
{
    return app.force_frame_capture || !app.last_list || !app.ui_submitted_frame ||
           app.platform_status.presentation_count == 0 ||
           app.ui_submitted_frame->buffer_size.width != size.width ||
           app.ui_submitted_frame->buffer_size.height != size.height ||
           app.ui_submitted_frame->scale != scale ||
           app.ui_submitted_frame->ui != app.installed_ui ||
           app.ui_submitted_frame->pixels_revision != app.scene->PixelsRevision();
}

bool ClientFrameCoordinator::Active() const noexcept
{
    return pending_.has_value();
}

bool ClientFrameCoordinator::HasOpportunity() const noexcept
{
    return pending_ && pending_->opportunity.has_value();
}

std::uint64_t ClientFrameCoordinator::ReprepareCount() const noexcept
{
    return reprepare_count_;
}

void ClientFrameCoordinator::MarkPreparationRequested() noexcept
{
    if (pending_) {
        pending_->preparation_requested = true;
    }
}

void ClientFrameCoordinator::Cancel(ClientApplication::Impl &app) noexcept
{
    if (app.scene) {
        app.scene->CancelBuild();
    }
    pending_.reset();
}

bool ClientFrameCoordinator::NeedsCapture(const ClientApplication::Impl &app,
                                          const PendingFrameBuild &pending) noexcept
{
    if (pending.preparation_requested && !app.queued_frame) {
        return true;
    }

    const bool geometry_changed =
        !app.queued_frame || app.queued_frame->configure_count != pending.configure_count ||
        app.queued_frame->buffer_size.width != pending.buffer_size.width ||
        app.queued_frame->buffer_size.height != pending.buffer_size.height ||
        app.queued_frame->scale != pending.scale || app.queued_frame->ui != pending.ui;
    if (geometry_changed || app.force_frame_capture || app.anchor_bindings_dirty) {
        return true;
    }

    return app.queued_frame->scene_revision != app.scene->TransactionRevision() ||
           app.queued_frame->pixels_revision != app.scene->PixelsRevision() ||
           app.queued_frame->theme_generation != pending.theme_generation ||
           app.queued_frame->resource_epoch != pending.resource_epoch;
}

bool ClientFrameCoordinator::TargetIdentityChanged(const ClientApplication::Impl &app,
                                                   const PendingFrameBuild &pending) noexcept
{
    const auto theme_generation = app.theme ? app.theme->generation : 0;
    const auto resource_epoch = app.commands.ResourceEpoch();
    const std::optional<runtime::PopupSurfaceIdentity> popup_identity =
        app.popup_configuration ? std::optional(app.popup_configuration->identity) : std::nullopt;
    return app.ui_metrics.buffer_size.width != pending.buffer_size.width ||
           app.ui_metrics.buffer_size.height != pending.buffer_size.height ||
           app.ui_metrics.scale != pending.scale || theme_generation != pending.theme_generation ||
           resource_epoch != pending.resource_epoch ||
           popup_identity != pending.popup_configure_identity ||
           app.rejected_popup_request != pending.rejected_popup_request;
}

void ClientFrameCoordinator::RefreshTargetFromApp(const ClientApplication::Impl &app,
                                                  PendingFrameBuild &pending) noexcept
{
    pending.configure_count = app.ui_configure_count;
    pending.buffer_size = app.ui_metrics.buffer_size;
    pending.scale = app.ui_metrics.scale;
    pending.theme_generation = app.theme ? app.theme->generation : 0;
    pending.resource_epoch = app.commands.ResourceEpoch();
    pending.popup_configure_identity =
        app.popup_configuration ? std::optional(app.popup_configuration->identity) : std::nullopt;
    pending.rejected_popup_request = app.rejected_popup_request;
    pending.pixels = ComputeNeedsPixels(app, pending.buffer_size, pending.scale);
}

std::shared_ptr<const runtime::FramePacket>
ClientFrameCoordinator::AssembleFramePacket(ClientApplication::Impl &app,
                                            const PendingFrameBuild &pending,
                                            runtime::FrameBuildPublication &published)
{
    if (app.next_frame_sequence == std::numeric_limits<std::uint64_t>::max()) {
        throw std::overflow_error("Frame sequence exhausted");
    }

    if (pending.sample_build && !app.submit_build_sampled) {
        app.submit_build_sampled = true;
        app.startup_stats.first_submit_build_us =
            static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
                                           std::chrono::steady_clock::now() - pending.started_at)
                                           .count());
    }

    if (published.display_list) {
        if (!app.last_list || !contracts::SamePaintCommands(app.last_list->commands,
                                                            published.display_list->commands)) {
            app.last_list =
                std::make_shared<const contracts::DisplayList>(std::move(*published.display_list));
        }
        app.last_list_inline_popup = published.popup_inline_rendered;
        app.last_image_uses = app.CollectImageUses(*app.last_list);
    }
    if (pending.needs_pixels && !app.last_list) {
        throw std::runtime_error("Scene has no pixel display list");
    }

    runtime::FramePacket packet;
    packet.sequence = ++app.next_frame_sequence;
    packet.ui = pending.ui;
    packet.theme_generation = pending.theme_generation;
    packet.resource_epoch = pending.resource_epoch;
    packet.configure_count = pending.configure_count;
    packet.buffer_size = pending.buffer_size;
    packet.scale = pending.scale;
    packet.display_list = app.last_list;
    packet.popup_inline_rendered = app.last_list_inline_popup;
    packet.image_uses = app.last_image_uses;
    app.ApplyPublishedPopupResult(published, packet);
    packet.surface_effects = app.scene->SurfaceEffects();
    packet.surface_anchors = ResolveBoundSurfaceAnchors(*app.scene, app.anchor_bindings);
    app.anchor_bindings_dirty = false;
    packet.input_regions = app.scene->InputRegions();
    packet.input_snapshot =
        published.input_snapshot ? published.input_snapshot : app.scene->CaptureInputSnapshot();
    packet.scene_revision = app.scene->TransactionRevision();
    packet.pixels_revision = app.scene->PixelsRevision();
    packet.animation_sample = app.scene->AnimationSample();
    return std::make_shared<const runtime::FramePacket>(std::move(packet));
}

void ClientFrameCoordinator::RestartPending(ClientApplication::Impl &app)
{
    if (app.scene) {
        app.scene->CancelBuild();
    }
    pending_->started = false;
    RefreshTargetFromApp(app, *pending_);
    ++reprepare_count_;
    ++app.render_stats.frame_repreparations;
}

bool ClientFrameCoordinator::StartSceneBuild(ClientApplication::Impl &app)
{
    app.scene->ReconcileForBuild();

    RefreshTargetFromApp(app, *pending_);
    const auto dirty = app.scene->PendingDirty();
    pending_->needs_pixels = pending_->pixels || runtime::Has(dirty, runtime::Dirty::Layout) ||
                             runtime::Has(dirty, runtime::Dirty::Paint);
    pending_->sample_build =
        pending_->needs_pixels && (!app.last_list || runtime::Has(dirty, runtime::Dirty::Layout) ||
                                   runtime::Has(dirty, runtime::Dirty::Paint));
    if (pending_->sample_build && !app.submit_build_sampled) {
        pending_->started_at = std::chrono::steady_clock::now();
    }

    app.scene->BeginBuild(contracts::WindowId{1},
                          app.BuildFrameOptions(pending_->scale, pending_->configure_count));
    pending_->started = true;
    return true;
}

void ClientFrameCoordinator::SettleOpportunity(ClientApplication::Impl &app,
                                               PendingFrameBuild settled)
{
    if (!settled.opportunity) {
        app.SyncAnimationSampling();
        return;
    }

    const auto &opportunity = *settled.opportunity;
    auto frame =
        settled.preparation_requested || app.HasUnsubmittedPixels() ? app.queued_frame : nullptr;
    PushPreparedFrameCommand(*app.bridge, runtime::PreparedFrameCommand{
                                              opportunity.ui, opportunity.worker,
                                              opportunity.configure_count, opportunity.id, frame});

    if (app.HasActiveAnimations()) {
        if (!app.animation_worker_active) {
            app.SyncAnimationSampling();
        } else if (!frame) {
            app.animation_deadline_ns = app.NextAnimationDeadlineNs(settled.animation_sample_now);
        }
    } else {
        app.SyncAnimationSampling();
    }
}

void ClientFrameCoordinator::BeginOpportunity(ClientApplication::Impl &app,
                                              const runtime::FrameOpportunityEvent &event)
{
    if (!app.scene || (!app.animation_worker_active && !app.frame_preparation_pending) ||
        event.ui != app.installed_ui || !app.worker_generation ||
        event.worker != *app.worker_generation || event.configure_count != app.ui_configure_count ||
        !event.id) {
        return;
    }

    if (pending_) {
        Cancel(app);
    }

    app.animation_deadline_ns.reset();
    const auto now = app.scene->AnimationNowNs();
    if (app.AdvanceAnimations(now)) {
        app.InvalidateQueuedFrame();
    }

    PendingFrameBuild next;
    next.opportunity = event;
    next.ui = app.installed_ui;
    next.worker = app.worker_generation;
    next.preparation_requested = app.frame_preparation_pending;
    next.animation_sample_now = now;
    RefreshTargetFromApp(app, next);
    app.frame_preparation_pending = false;
    pending_ = std::move(next);

    Advance(app);
}

void ClientFrameCoordinator::Advance(ClientApplication::Impl &app)
{
    if (!pending_) {
        return;
    }
    if (!app.scene || app.closed || app.failed) {
        Cancel(app);
        return;
    }
    if (pending_->ui != app.installed_ui || pending_->worker != app.worker_generation ||
        (pending_->opportunity &&
         pending_->opportunity->configure_count != app.ui_configure_count)) {
        Cancel(app);
        return;
    }

    if (!pending_->started) {
        RefreshTargetFromApp(app, *pending_);
        if (!NeedsCapture(app, *pending_)) {
            auto settled = std::move(*pending_);
            pending_.reset();
            SettleOpportunity(app, std::move(settled));
            return;
        }
        if (!StartSceneBuild(app)) {
            return;
        }
    } else if (app.scene->BuildStale() || TargetIdentityChanged(app, *pending_)) {
        RestartPending(app);
        if (!StartSceneBuild(app)) {
            return;
        }
    }

    static constexpr std::size_t kFrameBuildBatch = 1024;
    app.EnsureUiWorkBudget();
    while (!app.scene->BuildReady() && !app.scene->BuildStale() &&
           std::chrono::steady_clock::now() < app.owner_turn_deadline) {
        const auto used = app.scene->AdvanceBuild(kFrameBuildBatch, app.owner_turn_deadline);
        if (!used) {
            break;
        }
    }

    if (app.scene->BuildStale()) {
        RestartPending(app);
        return;
    }
    if (!app.scene->BuildReady()) {
        return;
    }

    auto published = app.scene->PublishBuild();
    if (published.status == runtime::FrameBuildPublishStatus::Stale) {
        RestartPending(app);
        return;
    }

    auto next = AssembleFramePacket(app, *pending_, published);
    app.queued_frame = std::move(next);
    app.force_frame_capture = false;

    auto settled = std::move(*pending_);
    pending_.reset();
    SettleOpportunity(app, std::move(settled));
}

void ClientFrameCoordinator::PrepareHeadless(ClientApplication::Impl &app, bool pixels,
                                             contracts::BufferSize size, double scale,
                                             int configure_count)
{
    Cancel(app);

    PendingFrameBuild request;
    request.ui = app.installed_ui;
    request.worker = app.worker_generation;
    request.configure_count = configure_count;
    request.buffer_size = size;
    request.scale = scale;
    request.theme_generation = app.theme ? app.theme->generation : 0;
    request.resource_epoch = app.commands.ResourceEpoch();
    request.pixels = pixels;
    pending_ = std::move(request);

    if (!StartSceneBuild(app)) {
        pending_.reset();
        return;
    }

    while (!app.scene->BuildReady() && !app.scene->BuildStale()) {
        app.scene->AdvanceBuild(1024, std::chrono::steady_clock::time_point::max());
    }

    auto published = app.scene->PublishBuild();
    if (published.status == runtime::FrameBuildPublishStatus::Stale) {
        pending_.reset();
        return;
    }

    auto next = AssembleFramePacket(app, *pending_, published);
    app.queued_frame = std::move(next);
    app.force_frame_capture = false;
    pending_.reset();
    app.SyncAnimationSampling();
}
} // namespace prism::sdk
