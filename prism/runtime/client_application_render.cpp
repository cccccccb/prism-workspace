#include "child_surface_intent_p.hpp"
#include "client_application_p.hpp"

namespace prism::sdk {
namespace {
std::uint64_t OrderedInputSequence(const runtime::RenderEvent &event)
{
    if (const auto *popup = std::get_if<runtime::PopupConfigureEvent>(&event)) {
        return popup->sequence;
    }
    if (const auto *popup = std::get_if<runtime::PopupClosedEvent>(&event)) {
        return popup->sequence;
    }
    if (const auto *popup = std::get_if<runtime::PopupInputEvent>(&event)) {
        return popup->sequence;
    }
    return std::get<runtime::SequencedWindowEvent>(event).sequence;
}

bool KeepDialogForParentConfigure(const runtime::Scene &scene,
                                  const std::optional<runtime::PopupConfigureEvent> &child,
                                  runtime::UiLoadId ui, const contracts::WindowMetrics &previous,
                                  const contracts::ConfigureEvent &next)
{
    if (!child || child->ui != ui || !child->request ||
        child->request->kind != runtime::ChildSurfaceKind::Dialog ||
        previous.logical_size != next.metrics.logical_size ||
        previous.buffer_size.width != next.metrics.buffer_size.width ||
        previous.buffer_size.height != next.metrics.buffer_size.height ||
        previous.scale != next.metrics.scale || next.metrics.scale != 1.0) {
        return false;
    }

    const auto &request = *child->request;
    return request.popup_token == scene.NativeSurfaceToken() &&
           request.active_node == scene.NativeSurfaceRoot() &&
           ChildParentConfigureMatches(request, std::uint64_t(next.configure_count),
                                       next.metrics.logical_size);
}
} // namespace

bool ClientApplication::Impl::ProcessRenderEvents(bool deliver)
{
    bool processed{};
    std::uint64_t processed_window_sequence{};
    std::optional<runtime::FrameOpportunityEvent> opportunity;
    while (auto event = bridge->render_events.TryPop()) {
        processed = true;
        if (!deliver || failed || closed ||
            bridge->terminal.Reason() != runtime::TerminalReason::None) {
            continue;
        }

        if (const auto *status = std::get_if<runtime::RenderStatusEvent>(&*event)) {
            ApplyRenderStatus(*status);
            continue;
        }
        if (close_accept_queued) {
            // A queued acceptance has already revoked frontend input. Continue
            // observing worker status, but never edit a document after its
            // final save/close decision from another event in this batch.
            continue;
        }
        if (const auto *uploaded = std::get_if<runtime::ImageUploadedEvent>(&*event)) {
            const auto version = uploaded->version;
            if (resources.Generation(version.id) == version.generation &&
                registered_images.contains(version.id.value)) {
                uploaded_image_versions.insert_or_assign(version.id.value, version.generation);
            }
            continue;
        }
        if (const auto *released = std::get_if<runtime::ImageReleasedEvent>(&*event)) {
            pending_release_versions.erase(
                {released->version.id.value, released->version.generation});
            continue;
        }
        if (const auto *submitted = std::get_if<runtime::SubmittedFrameEvent>(&*event)) {
            HandleSubmitted(*submitted);
            continue;
        }
        if (const auto *presentation = std::get_if<platform::PixelPresentation>(&*event)) {
            HandlePresentation(*presentation);
            continue;
        }
        if (const auto *submitted = std::get_if<runtime::PopupSubmittedEvent>(&*event)) {
            HandlePopupSubmitted(*submitted);
            continue;
        }
        if (std::holds_alternative<runtime::PopupPresentationEvent>(*event)) {
            // Child feedback belongs to its native target. It cannot satisfy
            // the root UI/Preview/Master presentation milestone.
            continue;
        }
        if (const auto *ready = std::get_if<runtime::FrameOpportunityEvent>(&*event)) {
            // A configure can retire an unanswered opportunity and issue a
            // replacement before the UI drains the reverse queue. Keep the
            // newest opportunity and validate its generation after the batch.
            opportunity = *ready;
            continue;
        }
        if (const auto *deco_cfg = std::get_if<runtime::DecorationConfigureEvent>(&*event)) {
            if (on_decoration_configure) {
                on_decoration_configure(deco_cfg->node_id, deco_cfg->width, deco_cfg->header_height,
                                        deco_cfg->corner_skirt);
            }
            continue;
        }
        if (const auto *deco_closed = std::get_if<runtime::DecorationClosedEvent>(&*event)) {
            if (on_decoration_closed) {
                on_decoration_closed(deco_closed->node_id);
            }
            continue;
        }
        if (const auto *deco_input = std::get_if<runtime::DecorationInputEvent>(&*event)) {
            if (on_decoration_input) {
                on_decoration_input(deco_input->node_id, deco_input->event);
            }
            continue;
        }

        const auto sequence = OrderedInputSequence(*event);
        if (!scene || !sequence || sequence <= last_processed_window_sequence) {
            bridge->terminal.Fail(runtime::TerminalReason::EventQueueFailure);
            FailFrontend();
            break;
        }
        last_processed_window_sequence = sequence;
        processed_window_sequence = sequence;

        if (const auto *configured = std::get_if<runtime::PopupConfigureEvent>(&*event)) {
            HandlePopupConfigure(*configured);
            continue;
        }
        if (const auto *closed_popup = std::get_if<runtime::PopupClosedEvent>(&*event)) {
            HandlePopupClosed(*closed_popup);
            continue;
        }
        if (const auto *input = std::get_if<runtime::PopupInputEvent>(&*event)) {
            if (runtime::Has(scene->PendingDirty(), runtime::Dirty::Layout)) {
                PublishFramePacket();
            }
            HandlePopupInput(*input);
            continue;
        }

        const auto &window = std::get<runtime::SequencedWindowEvent>(*event);

        // Input belongs to the UI load observed by the protocol owner. A
        // queued press from a replaced load must never target the new Scene.
        // Configure and Close describe the persistent surface, not a UI load.
        const bool configured = std::holds_alternative<contracts::ConfigureEvent>(window.event);
        const bool closing = std::holds_alternative<contracts::CloseRequestedEvent>(window.event);
        if (!configured && !closing && window.ui != installed_ui) {
            continue;
        }

        // A prior action in this ordered batch may have changed hit bounds.
        if (runtime::Has(scene->PendingDirty(), runtime::Dirty::Layout)) {
            PublishFramePacket();
        }
        HandleWindowEvent(window.event, window.input_snapshot);
        if (configured) {
            PublishFramePacket();
        }
    }

    if (!scene || failed || closed || bridge->terminal.Reason() != runtime::TerminalReason::None) {
        return processed;
    }

    if (processed_window_sequence) {
        // Fence changed pixels before acknowledging ordered input. Preparation
        // remains pending until an opportunity is answered; the acknowledgement
        // itself no longer waits for layout and drawing construction.
        PublishFramePacket();
        runtime::RenderCommand acknowledgment(
            runtime::UiEventsProcessedCommand{processed_window_sequence});
        if (bridge->render_commands.TryPush(std::move(acknowledgment)) !=
            runtime::QueuePushResult::Accepted) {
            bridge->terminal.Fail(runtime::TerminalReason::CommandQueueFailure);
            throw std::runtime_error("Render input acknowledgment unavailable");
        }
    }
    if (opportunity) {
        HandleFrameOpportunity(*opportunity);
    }
    return processed;
}

void ClientApplication::Impl::HandleWindowEvent(
    const contracts::WindowEvent &event, const std::shared_ptr<const runtime::InputSnapshot> &input)
{
    if (auto *configure = std::get_if<contracts::ConfigureEvent>(&event)) {
        if (configure->configure_count <= ui_configure_count) {
            throw std::runtime_error("Out-of-order Wayland configure event");
        }

        if (!KeepDialogForParentConfigure(*scene, popup_configuration, installed_ui, ui_metrics,
                                          *configure)) {
            ResetPopupSurface();
        }
        frame_coordinator.Cancel(*this);
        ui_metrics = configure->metrics;
        ui_configure_count = configure->configure_count;
        scene->SetViewport(configure->metrics.logical_size);
        queued_frame.reset();
        return;
    }

    if (std::holds_alternative<contracts::CloseRequestedEvent>(event)) {
        if (!close_accept_queued && (!on_close_requested || on_close_requested())) {
            AcceptClose();
        }
        return;
    }
    if (const auto *key = std::get_if<contracts::KeyEvent>(&event);
        key && on_key && !closed && !failed) {
        if (on_key(*key)) {
            return;
        }
    }
    const auto input_ui = installed_ui;
    const bool popup_key =
        std::holds_alternative<contracts::KeyEvent>(event) && scene->HasPopupSurfaceAdoption() &&
        ui_popup_submitted_frame && ui_popup_submitted_frame->ui == installed_ui &&
        ui_popup_submitted_frame->plan && input &&
        input->scene == ui_popup_submitted_frame->plan->request.scene &&
        input->owner_modal_epoch == scene->OwnerModalEpoch() &&
        ui_popup_submitted_frame->plan->input_snapshot &&
        ui_popup_submitted_frame->plan->input_snapshot->owner_modal_epoch ==
            scene->OwnerModalEpoch() &&
        input->popup_token == scene->PopupToken() &&
        ui_popup_submitted_frame->plan->request.popup_token == scene->PopupToken();
    const auto result =
        popup_key ? scene->HandlePopupSurfaceInput(event, ui_popup_submitted_identity,
                                                   ui_popup_submitted_frame->plan->input_snapshot)
                  : scene->HandleInput(event, input);
    CompleteInteractionResult(result, input_ui);
}

void ClientApplication::Impl::CompleteInteractionResult(const runtime::InteractionResult &result,
                                                        runtime::UiLoadId input_ui)
{
    ReconcileTooltip();
    if (result.changed) {
        queued_frame.reset();
        QueueRenderUpdate(true);
    }
    if (result.changed && HasActiveAnimations()) {
        // Input state changes can start a timeline without a business binding.
        // Stopping waits until PublishFramePacket retains the final pixels.
        SyncAnimationSampling();
    }
    if (result.control_edit) {
        control_delivery.Enqueue(input_ui, *result.control_edit);
    }
    DeliverInteractionEvents();
    if (on_hover && input_ui == installed_ui && !closed && !failed) {
        if (result.hover_leave) {
            on_hover(*result.hover_leave);
        }
        if (result.hover_enter && input_ui == installed_ui && !closed && !failed) {
            on_hover(*result.hover_enter);
        }
        for (const auto &watch_ev : result.watch_events) {
            if (input_ui != installed_ui || closed || failed) {
                break;
            }
            on_hover(watch_ev);
        }
    }
    if (result.text_edit && on_text_edit && input_ui == installed_ui && !closed && !failed) {
        on_text_edit(*result.text_edit);
    }
    if (result.activation && input_ui == installed_ui && !closed && !failed) {
        // The Scene has finished the input sequence before business code may
        // replace a region, install a new UI, or close this application.
        if (on_action) {
            on_action(*result.activation);
        }
    }
}

void ClientApplication::Impl::HandleSubmitted(const runtime::SubmittedFrameEvent &event)
{
    if (event.metadata_prepared && (!event.frame || event.frame->sequence != event.frame_sequence ||
                                    event.frame->ui != event.ui)) {
        bridge->terminal.Fail(runtime::TerminalReason::EventQueueFailure);
        FailFrontend();
        return;
    }
    if (event.kind == runtime::SubmittedKind::Pixels) {
        if (!event.metadata_prepared || !event.submission) {
            bridge->terminal.Fail(runtime::TerminalReason::EventQueueFailure);
            FailFrontend();
            return;
        }

        // A fast sequence of UI installations can evict an older load from
        // the two-slot presentation tracker before its ordered swap result is
        // consumed. That retired result is valid, but cannot prove that the
        // current UI was submitted or presented.
        const bool retired = event.ui.owner == installed_ui.owner && event.ui.generation > 0 &&
                             event.ui.generation < installed_ui.generation &&
                             !ui_presentation.Get(event.ui).installed;
        if (retired) {
            return;
        }

        if (!ui_presentation.Submit(event.ui, event.submission, event.feedback_expected)) {
            FailFrontend();
            return;
        }
        ui_submitted_frame = event.frame;
    }

    if (event.metadata_prepared && scene && event.ui == installed_ui) {
        const bool changed = scene->ApplyInputSnapshot(event.frame->input_snapshot);
        if (changed) {
            // A stationary pointer is rehit only after the worker adopted geometry.
            InvalidateQueuedFrame();
            QueueRenderUpdate(true);
            if (HasActiveAnimations()) {
                SyncAnimationSampling();
            }
        }
    }

    if (event.metadata_prepared && event.ui == installed_ui) {
        ui_root_metadata_frame = event.frame;
        ReconcileTooltip();
    }

    // A later Scene, theme or pixel update must not be acknowledged by an
    // older State/None/Pixels result waiting in the reverse queue.
    if (event.metadata_prepared && scene && event.ui == installed_ui &&
        event.scene_revision == scene->TransactionRevision() &&
        event.pixels_revision == scene->PixelsRevision() &&
        event.theme_generation == (theme ? theme->generation : 0) && !HasUnsubmittedPopupPixels()) {
        scene->AcknowledgeComposite();
    }
    if (event.kind == runtime::SubmittedKind::Pixels && on_ui_submitted) {
        on_ui_submitted(event.ui);
    }
    if (event.metadata_prepared && event.ui == installed_ui && pending_animation_finish_sequence &&
        event.frame_sequence >= *pending_animation_finish_sequence) {
        SyncAnimationSampling();
    }
}

void ClientApplication::Impl::HandlePresentation(const platform::PixelPresentation &event)
{
    const auto load = ui_presentation.Present(event);
    if (event.outcome != platform::PresentationOutcome::Discarded) {
        return;
    }
    const bool never_presented = platform_status.presentation_count == 0;
    const auto state = ui_presentation.Get(load);
    const bool current_unpresented = load == installed_ui && state.installed && !state.presented &&
                                     event.submission.value == state.last_submission;
    if (current_unpresented || never_presented) {
        queued_frame.reset();
        force_frame_capture = true;
        PublishFramePacket();
        QueueRenderRedraw(true);
    }
}

} // namespace prism::sdk
