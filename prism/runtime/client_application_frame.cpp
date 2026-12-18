#include "prism/contracts/paint_content.hpp"
#include "prism/runtime/popup_surface.hpp"

#include "client_application_p.hpp"

#include <chrono>
#include <limits>
#include <set>
#include <variant>

namespace prism::sdk {
std::shared_ptr<const std::vector<runtime::ImageVersion>>
ClientApplication::Impl::CollectImageUses(const contracts::DisplayList &list) const
{
    std::set<std::uint64_t> seen;
    std::vector<runtime::ImageVersion> uses;
    for (const auto &command : list.commands) {
        if (const auto *image = std::get_if<contracts::DrawImage>(&command)) {
            seen.insert(image->image.value);
        } else if (const auto *instance = std::get_if<contracts::PaintInstance>(&command)) {
            if (instance->content && instance->content->PreparedView()) {
                for (const auto image : instance->content->images) {
                    seen.insert(image.value);
                }
            } else {
                const contracts::PaintCommandView view(std::span(&command, 1));
                for (const auto *entry : view.Commands()) {
                    if (const auto *image = std::get_if<contracts::DrawImage>(entry)) {
                        seen.insert(image->image.value);
                    }
                }
            }
        }
    }

    // Reuse immutable dependency identities, never resource generations. The
    // owner must resolve every generation again for the newly captured frame.
    for (const auto value : seen) {
        const contracts::ResourceId image{value};
        const auto generation = resources.Generation(image);
        if (!generation) {
            throw std::runtime_error("Visible image has no live resource generation");
        }
        uses.push_back({image, generation});
    }
    return std::make_shared<const std::vector<runtime::ImageVersion>>(std::move(uses));
}

std::shared_ptr<const runtime::FramePacket>
ClientApplication::Impl::CaptureFramePacket(bool pixels, contracts::BufferSize size, double scale,
                                            int configure_count)
{
    if (next_frame_sequence == std::numeric_limits<std::uint64_t>::max()) {
        throw std::overflow_error("Frame sequence exhausted");
    }

    runtime::FramePacket packet;
    packet.sequence = ++next_frame_sequence;
    packet.ui = installed_ui;
    packet.theme_generation = theme ? theme->generation : 0;
    packet.resource_epoch = commands.ResourceEpoch();
    packet.configure_count = configure_count;
    packet.buffer_size = size;
    packet.scale = scale;

    scene->ReconcileForBuild();
    ReconcileOwnerTask();

    const auto dirty = scene->PendingDirty();
    const bool needs_pixels = pixels || runtime::Has(dirty, runtime::Dirty::Layout) ||
                              runtime::Has(dirty, runtime::Dirty::Paint);
    const bool sample_build =
        needs_pixels && (!last_list || runtime::Has(dirty, runtime::Dirty::Layout) ||
                         runtime::Has(dirty, runtime::Dirty::Paint));

    runtime::FrameBuildPublication published;
    {
        std::optional<FirstCallTimer> timer;
        if (sample_build) {
            timer.emplace(startup_stats.first_submit_build_us, submit_build_sampled);
        }
        scene->BeginBuild(contracts::WindowId{1}, BuildFrameOptions(scale, configure_count));
        while (!scene->BuildReady() && !scene->BuildStale()) {
            scene->AdvanceBuild(1024, std::chrono::steady_clock::time_point::max());
        }
        published = scene->PublishBuild();
    }

    if (published.display_list) {
        if (!last_list ||
            !contracts::SamePaintCommands(last_list->commands, published.display_list->commands)) {
            last_list =
                std::make_shared<const contracts::DisplayList>(std::move(*published.display_list));
        }
        last_image_uses = CollectImageUses(*last_list);
    }
    if (needs_pixels && !last_list) {
        throw std::runtime_error("Scene has no pixel display list");
    }

    // Even State-only packets retain the current pixels. A later forced redraw
    // can consume this same immutable view without returning to the live Scene.
    packet.display_list = last_list;
    packet.image_uses = last_image_uses;
    ApplyPublishedPopupResult(published, packet);
    packet.surface_effects = scene->SurfaceEffects();
    packet.input_regions = scene->InputRegions();
    packet.input_snapshot =
        published.input_snapshot ? published.input_snapshot : scene->CaptureInputSnapshot();
    ReconcileOwnerTask();
    // Record the state sample that produced this packet after preparation.
    // Submitted input geometry is adopted separately by HandleSubmitted.
    packet.scene_revision = scene->TransactionRevision();
    packet.pixels_revision = scene->PixelsRevision();
    packet.animation_sample = scene->AnimationSample();
    CaptureOwnerTaskPresentation(packet);
    return std::make_shared<const runtime::FramePacket>(std::move(packet));
}

void ClientApplication::Impl::PublishFramePacket(const runtime::FrameOpportunityEvent *opportunity)
{
    if (!scene || !ui_configure_count) {
        return;
    }
    ReconcileOwnerFeedback();
    if ((owner_confirmation || owner_file_view) &&
        runtime::Has(scene->PendingDirty(), runtime::Dirty::Layout)) {
        UpdateOwnerTaskProjection();
    }
    if (pending_owner_task) {
        return;
    }

    const auto metrics = ui_metrics;
    const auto size = metrics.buffer_size;
    const auto configure_count = ui_configure_count;
    const auto theme_generation = theme ? theme->generation : 0;
    const auto resource_epoch = commands.ResourceEpoch();
    const bool geometry_changed =
        !queued_frame || queued_frame->configure_count != configure_count ||
        queued_frame->buffer_size.width != size.width ||
        queued_frame->buffer_size.height != size.height || queued_frame->scale != metrics.scale ||
        queued_frame->ui != installed_ui;
    const bool pixels = force_frame_capture || !last_list || !ui_submitted_frame ||
                        ui_submitted_frame->buffer_size.width != size.width ||
                        ui_submitted_frame->buffer_size.height != size.height ||
                        ui_submitted_frame->scale != metrics.scale ||
                        ui_submitted_frame->ui != installed_ui ||
                        ui_submitted_frame->pixels_revision != scene->PixelsRevision();
    if (!geometry_changed && !force_frame_capture &&
        queued_frame->scene_revision == scene->TransactionRevision() &&
        queued_frame->pixels_revision == scene->PixelsRevision() &&
        queued_frame->theme_generation == theme_generation &&
        queued_frame->resource_epoch == resource_epoch) {
        return;
    }

    if (render_owner && !opportunity) {
        if (!frame_preparation_pending) {
            if (bridge->render_commands.TryPush(runtime::RenderCommand(runtime::PrepareFrameCommand{
                    installed_ui})) != runtime::QueuePushResult::Accepted) {
                bridge->terminal.Fail(runtime::TerminalReason::CommandQueueFailure);
                throw std::runtime_error("Frame preparation queue unavailable");
            }
            frame_preparation_pending = true;
        }
        return;
    }

    auto next = CaptureFramePacket(pixels, size, metrics.scale, configure_count);
    queued_frame = std::move(next);
    force_frame_capture = false;

    // Build may have started a state transition while reconciling geometry.
    // Keep the final animation frame queued before deciding to close its gate.
    SyncAnimationSampling();
}

} // namespace prism::sdk
