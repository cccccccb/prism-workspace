#include "wlr_output_frame_reuse.hpp"

extern "C" {
#include <wlr/backend/session.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_scene.h>
}

#include <cstddef>
#include <initializer_list>

namespace prism::wm {
OutputFrameReuse::OutputFrameReuse(wlr_output *output, wlr_session *session)
    : output_(output), session_(session)
{
    for (auto *listener :
         {&commit_, &renderer_destroy_, &renderer_lost_, &session_active_, &session_destroy_}) {
        listener->owner = this;
        wl_list_init(&listener->link.link);
    }
    commit_.link.notify = OnCommit;
    wl_signal_add(&output_->events.commit, &commit_.link);
    renderer_destroy_.link.notify = OnRendererDestroy;
    renderer_lost_.link.notify = OnReset;
    if (output_->renderer) {
        wl_signal_add(&output_->renderer->events.destroy, &renderer_destroy_.link);
        wl_signal_add(&output_->renderer->events.lost, &renderer_lost_.link);
    }
    session_active_.link.notify = OnReset;
    session_destroy_.link.notify = OnSessionDestroy;
    if (session_) {
        wl_signal_add(&session_->events.active, &session_active_.link);
        wl_signal_add(&session_->events.destroy, &session_destroy_.link);
    }
}

OutputFrameReuse::~OutputFrameReuse()
{
    Invalidate();
    for (auto *listener :
         {&commit_, &renderer_destroy_, &renderer_lost_, &session_active_, &session_destroy_}) {
        Detach(*listener);
    }
}

void OutputFrameReuse::Detach(Listener &listener)
{
    wl_list_remove(&listener.link.link);
    wl_list_init(&listener.link.link);
}

OutputFrameReuse *OutputFrameReuse::Owner(wl_listener *listener)
{
    return reinterpret_cast<Listener *>(reinterpret_cast<char *>(listener) -
                                        offsetof(Listener, link))
        ->owner;
}

void OutputFrameReuse::Invalidate()
{
    if (buffer_) {
        wlr_buffer_unlock(buffer_);
        buffer_ = nullptr;
    }
}

void OutputFrameReuse::OnReset(wl_listener *listener, void *)
{
    Owner(listener)->Invalidate();
}

void OutputFrameReuse::OnRendererDestroy(wl_listener *listener, void *)
{
    auto *self = Owner(listener);
    self->Invalidate();
    self->renderer_alive_ = false;
    Detach(self->renderer_destroy_);
    Detach(self->renderer_lost_);
}

void OutputFrameReuse::OnSessionDestroy(wl_listener *listener, void *)
{
    auto *self = Owner(listener);
    self->Invalidate();
    self->session_ = nullptr;
    Detach(self->session_active_);
    Detach(self->session_destroy_);
}

void OutputFrameReuse::OnCommit(wl_listener *listener, void *data)
{
    auto *self = Owner(listener);
    const auto *event = static_cast<const wlr_output_event_commit *>(data);
    const auto *state = event->state;
    // A modeset, gamma/colour change or external commit cannot seed this cache.
    if (state->committed & ~(WLR_OUTPUT_STATE_BUFFER | WLR_OUTPUT_STATE_DAMAGE)) {
        self->Invalidate();
        return;
    }
    if (!(state->committed & WLR_OUTPUT_STATE_BUFFER)) {
        return;
    }
    if (self->submitting_) {
        return;
    }
    self->Invalidate();
    if (self->recording_ && self->renderer_alive_ && !state->allow_reconfiguration) {
        self->buffer_ = wlr_buffer_lock(state->buffer);
    }
}

bool OutputFrameReuse::CommitScene(wlr_scene_output *scene, std::uint64_t revision)
{
    // The caller enables this owner only for composition (direct scanout disabled).
    recording_ = true;
    const bool success = wlr_scene_output_commit(scene, nullptr);
    recording_ = false;
    if (success) {
        revision_ = revision;
    } else {
        Invalidate();
    }
    return success;
}

OutputFrameReuse::Result OutputFrameReuse::Submit(wlr_scene_output *scene, std::uint64_t revision)
{
    if (!buffer_ || revision != revision_ || !renderer_alive_ || !session_ || !session_->active ||
        !output_->enabled || output_->frame_pending || !output_->hardware_cursor ||
        output_->software_cursor_locks || buffer_->width != output_->width ||
        buffer_->height != output_->height ||
        pixman_region32_not_empty(&scene->pending_commit_damage) ||
        pixman_region32_not_empty(&scene->damage_ring.current)) {
        return Result::Unavailable;
    }

    wlr_output_state state;
    wlr_output_state_init(&state);
    wlr_output_state_set_buffer(&state, buffer_);
    pixman_region32_t damage;
    pixman_region32_init(&damage);
    wlr_output_state_set_damage(&state, &damage);
    submitting_ = true;
    const bool success = wlr_output_commit_state(output_, &state);
    submitting_ = false;
    wlr_output_state_finish(&state);
    pixman_region32_fini(&damage);

    if (!success) {
        Invalidate();
    }
    return success ? Result::Submitted : Result::Failed;
}
} // namespace prism::wm
