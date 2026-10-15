#pragma once

#include <cstdint>
extern "C" {
#include <wayland-server-core.h>
}

struct wlr_buffer;
struct wlr_output;
struct wlr_scene_output;
struct wlr_session;

namespace prism::wm {
// Owns one completed composition. Never owns client buffers or rotates scene damage.
class OutputFrameReuse {
public:
    enum class Result { Unavailable, Submitted, Failed };

    OutputFrameReuse(wlr_output *output, wlr_session *session);
    ~OutputFrameReuse();
    OutputFrameReuse(const OutputFrameReuse &) = delete;
    OutputFrameReuse &operator=(const OutputFrameReuse &) = delete;

    bool CommitScene(wlr_scene_output *scene, std::uint64_t revision);
    Result Submit(wlr_scene_output *scene, std::uint64_t revision);
    void Invalidate();

private:
    struct Listener {
        wl_listener link{};
        OutputFrameReuse *owner{};
    };

    static OutputFrameReuse *Owner(wl_listener *listener);
    static void OnCommit(wl_listener *, void *);
    static void OnReset(wl_listener *, void *);
    static void OnRendererDestroy(wl_listener *, void *);
    static void OnSessionDestroy(wl_listener *, void *);
    static void Detach(Listener &listener);

    wlr_output *output_{};
    wlr_session *session_{};
    wlr_buffer *buffer_{};
    std::uint64_t revision_{};
    bool recording_{}, submitting_{}, renderer_alive_{true};
    Listener commit_, renderer_destroy_, renderer_lost_, session_active_, session_destroy_;
};
} // namespace prism::wm
