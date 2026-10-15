#include "../prism/src/wm/wlr_output_frame_reuse.hpp"

extern "C" {
#include <wlr/backend/headless.h>
#include <wlr/backend/session.h>
#include <wlr/interfaces/wlr_output.h>
#include <wlr/render/allocator.h>
#include <wlr/render/pixman.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/types/wlr_scene.h>
}

#include <cassert>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

namespace {
using Reuse = prism::wm::OutputFrameReuse;

struct TestOutput {
    wlr_output output{};
    bool reject{};
    unsigned commits{};
    wlr_buffer *last{};

    static void Destroy(wlr_output *output)
    {
        delete reinterpret_cast<TestOutput *>(output);
    }

    static bool Commit(wlr_output *output, const wlr_output_state *state)
    {
        auto *self = reinterpret_cast<TestOutput *>(output);
        if (self->reject) {
            return false;
        }
        ++self->commits;
        if (state->committed & WLR_OUTPUT_STATE_BUFFER) {
            self->last = state->buffer;
        }
        return true;
    }
};

std::vector<unsigned char> Pixels(wlr_buffer *buffer)
{
    void *data{};
    std::uint32_t format{};
    std::size_t stride{};
    assert(wlr_buffer_begin_data_ptr_access(buffer, WLR_BUFFER_DATA_PTR_ACCESS_READ, &data, &format,
                                            &stride));
    std::vector<unsigned char> pixels(buffer->width * buffer->height * 4);
    for (int row = 0; row < buffer->height; ++row) {
        std::memcpy(pixels.data() + row * buffer->width * 4,
                    static_cast<unsigned char *>(data) + row * stride, buffer->width * 4);
    }
    wlr_buffer_end_data_ptr_access(buffer);
    return pixels;
}

void Verify()
{
    auto *display = wl_display_create();
    assert(display);
    auto *loop = wl_display_get_event_loop(display);
    auto *backend = wlr_headless_backend_create(loop);
    auto *renderer = wlr_pixman_renderer_create();
    assert(backend && renderer);
    auto *allocator = wlr_allocator_autocreate(backend, renderer);
    assert(allocator);
    auto &target = *new TestOutput;
    static const wlr_output_impl impl{.destroy = TestOutput::Destroy, .commit = TestOutput::Commit};
    wlr_output_state initial;
    wlr_output_state_init(&initial);
    wlr_output_state_set_custom_mode(&initial, 64, 48, 60000);
    wlr_output_state_set_enabled(&initial, true);
    wlr_output_init(&target.output, backend, &impl, loop, &initial);
    wlr_output_state_finish(&initial);
    assert(wlr_output_init_render(&target.output, allocator, renderer));
    auto *scene = wlr_scene_create();
    scene->direct_scanout = false;
    auto *scene_output = wlr_scene_output_create(scene, &target.output);
    const float red[]{1, 0, 0, 1};
    auto *rect = wlr_scene_rect_create(&scene->tree, 64, 48, red);
    assert(rect && scene_output);
    wlr_session session{};
    session.active = true;
    wl_signal_init(&session.events.active);
    wl_signal_init(&session.events.destroy);
    wlr_output_cursor cursor{};
    auto reuse = std::make_unique<Reuse>(&target.output, &session);
    assert(reuse->Submit(scene_output, 1) == Reuse::Result::Unavailable);
    assert(reuse->CommitScene(scene_output, 1));
    auto *first = target.last;
    assert(first && first->n_locks > 0);
    const auto initial_pixels = Pixels(first);
    // Backend frame completion admits the next commit. No scene damage is changed.
    wlr_output_send_frame(&target.output);
    target.output.hardware_cursor = &cursor;
    assert(reuse->Submit(scene_output, 2) == Reuse::Result::Unavailable);
    target.output.software_cursor_locks = 1;
    assert(reuse->Submit(scene_output, 1) == Reuse::Result::Unavailable);
    target.output.software_cursor_locks = 0;
    const auto locks = first->n_locks;
    const auto sequence = target.output.commit_seq;
    assert(reuse->Submit(scene_output, 1) == Reuse::Result::Submitted);
    assert(target.last == first && first->n_locks == locks);
    assert(Pixels(target.last) == initial_pixels);
    assert(target.output.commit_seq == sequence + 1);
    assert(reuse->Submit(scene_output, 1) == Reuse::Result::Unavailable);
    wlr_output_send_frame(&target.output);

    wlr_scene_node_set_position(&rect->node, 1, 0);
    assert(reuse->Submit(scene_output, 1) == Reuse::Result::Unavailable);
    target.output.hardware_cursor = nullptr;
    assert(reuse->CommitScene(scene_output, 2));
    assert(target.last != first);
    const auto changed_pixels = Pixels(target.last);
    assert(changed_pixels != initial_pixels);
    wlr_output_send_frame(&target.output);
    target.output.hardware_cursor = &cursor;
    assert(reuse->Submit(scene_output, 2) == Reuse::Result::Submitted);
    assert(Pixels(target.last) == changed_pixels);
    wlr_output_send_frame(&target.output);

    target.reject = true;
    assert(reuse->Submit(scene_output, 2) == Reuse::Result::Failed);
    assert(reuse->Submit(scene_output, 2) == Reuse::Result::Unavailable);
    target.reject = false;
    target.output.hardware_cursor = nullptr;
    wlr_output_update_needs_frame(&target.output);
    assert(reuse->CommitScene(scene_output, 3));
    wlr_output_send_frame(&target.output);
    target.output.hardware_cursor = &cursor;
    session.active = false;
    wl_signal_emit_mutable(&session.events.active, nullptr);
    session.active = true;
    assert(reuse->Submit(scene_output, 3) == Reuse::Result::Unavailable);

    target.output.hardware_cursor = nullptr;
    wlr_output_update_needs_frame(&target.output);
    assert(reuse->CommitScene(scene_output, 4));
    wlr_output_send_frame(&target.output);
    target.output.hardware_cursor = &cursor;
    wlr_output_state config;
    wlr_output_state_init(&config);
    wlr_output_state_set_scale(&config, 2);
    assert(wlr_output_commit_state(&target.output, &config));
    wlr_output_state_finish(&config);
    assert(reuse->Submit(scene_output, 4) == Reuse::Result::Unavailable);

    target.output.hardware_cursor = nullptr;
    assert(reuse->CommitScene(scene_output, 5));
    wlr_output_send_frame(&target.output);
    target.output.hardware_cursor = &cursor;
    wl_signal_emit_mutable(&session.events.destroy, nullptr);
    assert(reuse->Submit(scene_output, 5) == Reuse::Result::Unavailable);
    target.output.hardware_cursor = nullptr;
    reuse.reset();
    wlr_scene_node_destroy(&scene->tree.node);
    wlr_output_destroy(&target.output);
    wlr_allocator_destroy(allocator);
    wlr_renderer_destroy(renderer);
    wlr_backend_destroy(backend);
    wl_display_destroy(display);
}
} // namespace

int main()
{
    Verify();
    std::puts(
        "WM output reuse: ownership, damage, revision, cursor, failure, session and config passed");
}
