#include "prism/contracts/paint_content.hpp"
#include "prism/runtime/popup_surface.hpp"

#include "client_application_p.hpp"

#include <limits>
#include <set>
#include <stdexcept>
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

void ClientApplication::Impl::PublishFramePacket()
{
    if (!scene || !ui_configure_count) {
        return;
    }
    ReconcileOwnerFeedback();
    if ((owner_confirmation || owner_file_view) &&
        runtime::Has(scene->PendingDirty(), runtime::Dirty::Layout)) {
        UpdateOwnerTaskProjection(false);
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

    if (render_owner) {
        if (frame_coordinator.HasOpportunity()) {
            frame_coordinator.MarkPreparationRequested();
            return;
        }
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

    frame_coordinator.PrepareHeadless(*this, pixels, size, metrics.scale, configure_count);
}
} // namespace prism::sdk
