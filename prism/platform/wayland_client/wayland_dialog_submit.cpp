#include "presentation-time-client-protocol.h"
#include "prism/platform/wayland_dialog.hpp"
#include "prism/platform/wayland_window.hpp"

#include <limits>
#include <utility>
#include <wayland-client.h>

namespace prism::platform {
WaylandDialogTarget WaylandDialog::Target() const noexcept
{
    return IsConfigured() ? WaylandDialogTarget{surface_lifetime_id_, configure_->generation}
                          : WaylandDialogTarget{};
}

bool WaylandDialog::Matches(const WaylandDialogTarget &target) const noexcept
{
    return target && target == Target() && parent_ && !parent_->closing_ &&
           !parent_->deferred_close_ && !parent_->failed_;
}

PixelSubmissionId WaylandDialog::LastPixelSubmission() const noexcept
{
    return last_pixel_submission_;
}

bool WaylandDialog::FrameCallbackPending() const noexcept
{
    return frame_callback_ != nullptr;
}

bool WaylandDialog::SurfaceStatePending() const noexcept
{
    return IsConfigured() && state_pending_;
}

bool WaylandDialog::PresentationPending(PixelSubmissionId submission) const noexcept
{
    if (!submission) {
        return false;
    }
    for (const auto &pending : feedbacks_) {
        if (pending.submission == submission) {
            return true;
        }
    }
    return false;
}

bool WaylandDialog::PresentationCapacityAvailable() const noexcept
{
    if (!parent_->presentation_) {
        return true;
    }
    for (const auto &pending : feedbacks_) {
        if (!pending.submission) {
            return true;
        }
    }
    return false;
}

bool WaylandDialog::TrackPresentation(PixelSubmissionId submission)
{
    if (!parent_->presentation_) {
        return true;
    }
    for (auto &pending : feedbacks_) {
        if (pending.submission) {
            continue;
        }
        auto *feedback = wp_presentation_feedback(parent_->presentation_, surface_);
        if (!feedback) {
            return false;
        }
        static const wp_presentation_feedback_listener listener{.sync_output = PresentationOutput,
                                                                .presented = PresentationDone,
                                                                .discarded = PresentationDiscarded};
        if (wp_presentation_feedback_add_listener(feedback, &listener, this) < 0) {
            wp_presentation_feedback_destroy(feedback);
            return false;
        }
        pending = {feedback, Target(), submission, false};
        return true;
    }
    return false;
}

SubmitResult WaylandDialog::SubmitPixels(const WaylandDialogTarget &expected,
                                         const std::function<bool()> &commit_pixels)
{
    if (!Matches(expected) || !buffer_layout_ || !buffer_layout_applied_ || !commit_pixels ||
        submitting_) {
        return SubmitResult::None;
    }
    if (frame_callback_ || !PresentationCapacityAvailable()) {
        return SubmitResult::AwaitFrame;
    }
    if (last_pixel_submission_.value == std::numeric_limits<std::uint64_t>::max()) {
        Close(WaylandDialogCloseReason::ProtocolFailure);
        return SubmitResult::Failed;
    }

    const PixelSubmissionId submission{last_pixel_submission_.value + 1};
    frame_callback_ = wl_surface_frame(surface_);
    if (!frame_callback_) {
        Close(WaylandDialogCloseReason::ProtocolFailure);
        return SubmitResult::Failed;
    }
    frame_target_ = expected;
    frame_submission_ = submission;
    static const wl_callback_listener listener{.done = FrameDone};
    if (wl_callback_add_listener(frame_callback_, &listener, this) < 0 ||
        !TrackPresentation(submission)) {
        Close(WaylandDialogCloseReason::ProtocolFailure);
        return SubmitResult::Failed;
    }

    const auto alive = callback_alive_;
    bool committed{};
    submitting_ = true;
    try {
        committed = commit_pixels();
    } catch (...) {
        committed = false;
    }
    if (!*alive) {
        return SubmitResult::Failed;
    }
    submitting_ = false;
    if (!committed || !Matches(expected)) {
        Close(WaylandDialogCloseReason::ProtocolFailure);
        return SubmitResult::Failed;
    }

    last_pixel_submission_ = submission;
    committed_target_ = expected;
    committed_buffer_layout_ = buffer_layout_;
    state_pending_ = false;
    for (auto &pending : feedbacks_) {
        if (pending.submission == submission) {
            pending.committed = true;
        }
    }
    return SubmitResult::Pixels;
}

SubmitResult WaylandDialog::SubmitState(const WaylandDialogTarget &expected)
{
    if (!Matches(expected) || committed_target_ != expected || !last_pixel_submission_ ||
        !committed_buffer_layout_ || !buffer_layout_ ||
        *committed_buffer_layout_ != *buffer_layout_ || submitting_) {
        return SubmitResult::AwaitFrame;
    }
    if (!state_pending_) {
        return SubmitResult::None;
    }

    wl_surface_commit(surface_);
    state_pending_ = false;
    return SubmitResult::State;
}

bool WaylandDialog::CommitAttachedBuffer()
{
    wl_surface_attach(surface_, attached_buffer_, 0, 0);
    wl_surface_damage_buffer(surface_, 0, 0, attached_width_, attached_height_);
    wl_surface_commit(surface_);
    return true;
}

void WaylandDialog::FrameDone(void *data, wl_callback *callback, std::uint32_t)
{
    auto &self = *static_cast<WaylandDialog *>(data);
    if (callback != self.frame_callback_) {
        return;
    }
    wl_callback_destroy(callback);
    self.frame_callback_ = nullptr;
    const auto target = std::exchange(self.frame_target_, {});
    const auto submission = std::exchange(self.frame_submission_, {});
    if (self.Matches(target)) {
        self.Emit(WaylandDialogFrameReady{target, submission});
    }
}

void WaylandDialog::PresentationOutput(void *, struct wp_presentation_feedback *, wl_output *)
{
}

void WaylandDialog::FinishPresentation(struct wp_presentation_feedback *feedback,
                                       PresentationOutcome outcome)
{
    for (auto &pending : feedbacks_) {
        if (pending.handle != feedback) {
            continue;
        }
        const WaylandDialogPresentation event{pending.target, {pending.submission, outcome}};
        const bool committed = pending.committed;
        wp_presentation_feedback_destroy(feedback);
        pending = {};
        if (!committed || !Matches(event.target)) {
            return;
        }
        if (outcome == PresentationOutcome::Discarded && frame_callback_ &&
            frame_submission_ == event.presentation.submission) {
            wl_callback_destroy(frame_callback_);
            frame_callback_ = nullptr;
            frame_target_ = {};
            frame_submission_ = {};
        }
        EmitPresentation(event);
        return;
    }
}

void WaylandDialog::PresentationDone(void *data, struct wp_presentation_feedback *feedback,
                                     std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t,
                                     std::uint32_t, std::uint32_t, std::uint32_t)
{
    static_cast<WaylandDialog *>(data)->FinishPresentation(feedback,
                                                           PresentationOutcome::Presented);
}

void WaylandDialog::PresentationDiscarded(void *data, struct wp_presentation_feedback *feedback)
{
    static_cast<WaylandDialog *>(data)->FinishPresentation(feedback,
                                                           PresentationOutcome::Discarded);
}

void WaylandDialog::SetPresentationHandler(
    std::function<void(const WaylandDialogPresentation &)> handler)
{
    presentation_handler_ = std::move(handler);
}

void WaylandDialog::EmitPresentation(const WaylandDialogPresentation &event) noexcept
{
    const auto alive = callback_alive_;
    const auto lifetime = lifetime_generation_;
    try {
        const auto handler = presentation_handler_;
        if (handler) {
            handler(event);
        }
    } catch (...) {
        if (*alive && lifetime == lifetime_generation_) {
            Close(WaylandDialogCloseReason::ProtocolFailure);
        }
    }
}

WaylandDialog::RetiredSubmission WaylandDialog::RetireSubmission() noexcept
{
    RetiredSubmission retired;
    retired.inputs = TakeInputCancellation();
    if (frame_callback_) {
        wl_callback_destroy(frame_callback_);
    }
    frame_callback_ = nullptr;
    frame_target_ = {};
    frame_submission_ = {};
    committed_buffer_layout_.reset();
    state_pending_ = false;
    const auto pending_feedbacks = std::exchange(feedbacks_, {});
    for (std::size_t i = 0; i < pending_feedbacks.size(); ++i) {
        const auto &pending = pending_feedbacks[i];
        if (pending.handle) {
            wp_presentation_feedback_destroy(pending.handle);
        }
        if (pending.submission && pending.committed) {
            retired.presentations[i] = WaylandDialogPresentation{
                pending.target, {pending.submission, PresentationOutcome::Discarded}};
        }
    }
    return retired;
}

void WaylandDialog::DeliverRetiredSubmission(const RetiredSubmission &retired) noexcept
{
    const auto alive = callback_alive_;
    for (const auto &input : retired.inputs) {
        if (input) {
            EmitInput(*input);
            if (!*alive) {
                return;
            }
        }
    }
    for (const auto &presentation : retired.presentations) {
        if (presentation) {
            EmitPresentation(*presentation);
            if (!*alive) {
                return;
            }
        }
    }
}

void WaylandDialog::RevokeSubmission() noexcept
{
    const auto retired = RetireSubmission();
    DeliverRetiredSubmission(retired);
}
} // namespace prism::platform
