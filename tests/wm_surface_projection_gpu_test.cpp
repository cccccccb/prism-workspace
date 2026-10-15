#include "../prism/src/wm/wlr_offscreen_allocator.hpp"
#include "../prism/src/wm/wlr_surface_projection.hpp"
#include "../prism/src/wm/wlr_surface_projection_p.hpp"
#include "presentation-time-client-protocol.h"
#include "prism/wm/xdg_view.hpp"

extern "C" {
#include <drm_fourcc.h>
#include <wlr/backend.h>
#include <wlr/backend/headless.h>
#include <wlr/render/allocator.h>
#include <wlr/render/egl.h>
#include <wlr/render/gles2.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/render/wlr_texture.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_presentation_time.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_shm.h>
#include <wlr/types/wlr_xdg_shell.h>
}

#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <poll.h>
#include <stdexcept>
#include <string>
#include <sys/mman.h>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>
#include <wayland-client.h>

namespace {
using namespace prism;

void Require(bool condition, const char *message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

struct SharedBuffer {
    wl_buffer *buffer{};
    void *pixels{MAP_FAILED};
    std::size_t size{};

    ~SharedBuffer()
    {
        if (buffer) {
            wl_buffer_destroy(buffer);
        }
        if (pixels != MAP_FAILED) {
            munmap(pixels, size);
        }
    }
};

struct Pixels {
    int width{}, height{};
    std::vector<std::array<std::uint8_t, 4>> values;

    const std::array<std::uint8_t, 4> &Center() const
    {
        return values[std::size_t(height / 2) * width + width / 2];
    }
};

void PrintWork(const char *label, const wm::SurfaceProjection::WorkCounters &counters)
{
    std::printf("WM projection %s: group_passes=%llu projection_passes=%llu "
                "group_pixels=%llu projection_pixels=%llu source_leaves=%llu "
                "group_attempts=%llu projection_attempts=%llu\n",
                label, static_cast<unsigned long long>(counters.group_passes),
                static_cast<unsigned long long>(counters.projection_passes),
                static_cast<unsigned long long>(counters.group_pixels),
                static_cast<unsigned long long>(counters.projection_pixels),
                static_cast<unsigned long long>(counters.source_leaves),
                static_cast<unsigned long long>(counters.group_pass_attempts),
                static_cast<unsigned long long>(counters.projection_pass_attempts));
}

class Fixture {
public:
    struct Listener {
        wl_listener listener{};
        Fixture *owner{};
    } new_surface;

    Fixture()
    {
        server = wl_display_create();
        Require(server, "Cannot create isolated Wayland server");
        backend = wlr_headless_backend_create(wl_display_get_event_loop(server));
        Require(backend, "Cannot create headless backend");
        Require(wlr_presentation_create(server, backend), "Cannot create presentation global");
        render_fd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC);
        Require(render_fd >= 0, "Cannot open GPU render node");
        renderer = wlr_gles2_renderer_create_with_drm_fd(render_fd);
        Require(renderer, "Cannot create real GLES renderer");
        PrintRenderer();
        allocator = wlr_allocator_autocreate(backend, renderer);
        Require(allocator, "Cannot create real GPU allocator");
        offscreen_allocator = wm::CreateOffscreenAllocator(renderer, allocator);
        Require(offscreen_allocator, "Cannot create offscreen allocator");
        compositor = wlr_compositor_create(server, 5, renderer);
        Require(compositor && wlr_shm_create_with_renderer(server, 1, renderer),
                "Cannot create compositor/SHM globals");
        new_surface.owner = this;
        new_surface.listener.notify = NewSurface;
        wl_signal_add(&compositor->events.new_surface, &new_surface.listener);

        scene = wlr_scene_create();
        Require(scene, "Cannot create scene");
        scene->direct_scanout = false;
        output = wlr_headless_add_output(backend, 256, 192);
        Require(output && wlr_output_init_render(output, allocator, renderer),
                "Cannot create GPU headless output");
        scene_output = wlr_scene_output_create(scene, output);
        Require(scene_output, "Cannot create scene output");
        wlr_output_state initial{};
        wlr_output_state_init(&initial);
        wlr_output_state_set_enabled(&initial, true);
        const bool configured = wlr_output_commit_state(output, &initial);
        wlr_output_state_finish(&initial);
        Require(configured && wlr_backend_start(backend), "Cannot start headless output");
        wlr_output_create_global(output, server);

        int sockets[2];
        Require(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets) == 0,
                "Cannot create private Wayland connection");
        Require(wl_client_create(server, sockets[0]), "Cannot create server client");
        client = wl_display_connect_to_fd(sockets[1]);
        Require(client, "Cannot create client display");
        registry = wl_display_get_registry(client);
        static constexpr wl_registry_listener registry_events{Global, GlobalRemove};
        wl_registry_add_listener(registry, &registry_events, this);
        Sync();
        Require(client_compositor && shm && client_output && presentation,
                "Missing required client globals");
        surface = wl_compositor_create_surface(client_compositor);
        static constexpr wl_surface_listener surface_events{Enter, Leave, PreferredScale,
                                                            PreferredTransform};
        wl_surface_add_listener(surface, &surface_events, this);
        Sync();
        Require(source, "The server did not create a source surface");

        base.surface = source;
        toplevel.base = &base;
        view.toplevel = &toplevel;
        view.scene_tree = wlr_scene_tree_create(&scene->tree);
        view.x = 48;
        view.y = 40;
        view.width = 128;
        view.height = 96;
        view.mapped = view.visible = true;
        wlr_scene_node_set_position(&view.scene_tree->node, view.x, view.y);
        Repaint(0xFFFF0000);
        wlr_surface_map(source);
        native = wlr_scene_surface_create(view.scene_tree, source);
        Require(native, "Cannot create a real source scene_surface");
        Sync();
        Require(enters == 1 && leaves == 0, "Initial source output visibility is wrong");
    }

    ~Fixture()
    {
        projection.reset();
        buffers.clear();
        if (client) {
            wl_display_disconnect(client);
        }
        wl_display_destroy_clients(server);
        wl_list_remove(&new_surface.listener.link);
        wlr_scene_node_destroy(&scene->tree.node);
        wlr_allocator_destroy(offscreen_allocator);
        wlr_allocator_destroy(allocator);
        wlr_renderer_destroy(renderer);
        wlr_backend_destroy(backend);
        wl_display_destroy(server);
        close(render_fd);
    }

    void Sync()
    {
        bool done{};
        auto *callback = wl_display_sync(client);
        static constexpr wl_callback_listener events{Done};
        wl_callback_add_listener(callback, &events, &done);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (!done) {
            Require(std::chrono::steady_clock::now() < deadline, "Wayland sync timed out");
            Require(wl_display_flush(client) >= 0 || errno == EAGAIN, "Client flush failed");
            Require(wl_event_loop_dispatch(wl_display_get_event_loop(server), 1) >= 0,
                    "Server dispatch failed");
            wl_display_flush_clients(server);
            pollfd input{wl_display_get_fd(client), POLLIN, 0};
            const int ready = poll(&input, 1, 5);
            Require(ready >= 0 || errno == EINTR, "Client poll failed");
            if (ready > 0) {
                Require(wl_display_dispatch(client) >= 0, "Client dispatch failed");
            }
        }
    }

    void Repaint(std::uint32_t color)
    {
        auto buffer = std::make_unique<SharedBuffer>();
        buffer->size = std::size_t(128 * 96 * 4);
        const int fd = memfd_create("wm-projection-gpu-test", MFD_CLOEXEC);
        Require(fd >= 0 && ftruncate(fd, off_t(buffer->size)) == 0,
                "Cannot create SHM buffer storage");
        buffer->pixels = mmap(nullptr, buffer->size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        Require(buffer->pixels != MAP_FAILED, "Cannot map SHM buffer");
        auto *pool = wl_shm_create_pool(shm, fd, int(buffer->size));
        close(fd);
        Require(pool, "Cannot create SHM pool");
        buffer->buffer =
            wl_shm_pool_create_buffer(pool, 0, 128, 96, 128 * 4, WL_SHM_FORMAT_ARGB8888);
        wl_shm_pool_destroy(pool);
        Require(buffer->buffer, "Cannot create SHM buffer");
        std::fill_n(static_cast<std::uint32_t *>(buffer->pixels), 128 * 96, color);
        wl_surface_attach(surface, buffer->buffer, 0, 0);
        wl_surface_damage_buffer(surface, 0, 0, 128, 96);
        wl_surface_commit(surface);
        buffers.push_back(std::move(buffer));
        Sync();
    }

    void RequestFrame()
    {
        auto *callback = wl_surface_frame(surface);
        static constexpr wl_callback_listener events{FrameDone};
        wl_callback_add_listener(callback, &events, this);
        auto *feedback = wp_presentation_feedback(presentation, surface);
        static constexpr wp_presentation_feedback_listener presentation_events{
            PresentationOutput, Presented, Discarded};
        wp_presentation_feedback_add_listener(feedback, &presentation_events, this);
        wl_surface_commit(surface);
        Sync();
    }

    bool Render(bool prepare = true)
    {
        if (prepare) {
            Require(projection->Prepare(nullptr), "GPU projection preparation failed");
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        while (output->frame_pending) {
            Require(std::chrono::steady_clock::now() < deadline, "Output frame wait timed out");
            Require(wl_event_loop_dispatch(wl_display_get_event_loop(server), 5) >= 0,
                    "Output frame dispatch failed");
        }
        const auto before = output->commit_seq;
        Require(wlr_scene_output_commit(scene_output, nullptr), "Scene output commit failed");
        Require(output->commit_seq != before, "Projection output unexpectedly skipped commit");
        const bool finished = projection->SubmittedFrame(true);
        timespec now{};
        clock_gettime(CLOCK_MONOTONIC, &now);
        wlr_scene_output_send_frame_done(scene_output, &now);
        Sync();
        return finished;
    }

    Pixels Read()
    {
        wlr_scene_buffer *proxy{};
        wlr_scene_node *node;
        wl_list_for_each(node, &scene->tree.children, link)
        {
            if (node->type == WLR_SCENE_NODE_BUFFER && projection->OwnsNode(node)) {
                proxy = wlr_scene_buffer_from_node(node);
            }
        }
        Require(proxy, "Projection did not publish a scene buffer proxy");
        auto *texture = proxy->texture;
        const bool imported = texture == nullptr;
        if (!texture && proxy->buffer) {
            texture = wlr_texture_from_buffer(renderer, proxy->buffer);
        }
        Require(texture, "Cannot import projection buffer for test readback");
        Pixels pixels;
        pixels.width = proxy->dst_width ? proxy->dst_width : int(texture->width);
        pixels.height = proxy->dst_height ? proxy->dst_height : int(texture->height);
        pixels.values.resize(std::size_t(pixels.width) * pixels.height);
        // Read the presentation, including crop/scaling/group opacity, rather
        // than assuming the proxy always contains a pre-rendered Project result.
        wm::projection_detail::TargetPool pool;
        bool allocated{};
        auto target = pool.Acquire(renderer, offscreen_allocator, pixels.width, pixels.height,
                                   false, allocated);
        Require(bool(target), "Cannot allocate presentation readback");
        auto *pass = wlr_renderer_begin_buffer_pass(renderer, target->buffer, nullptr);
        Require(pass, "Cannot begin presentation readback");
        wlr_render_texture_options paint{};
        paint.texture = texture;
        paint.src_box = proxy->src_box;
        paint.dst_box = {0, 0, pixels.width, pixels.height};
        paint.alpha = &proxy->opacity;
        paint.blend_mode = WLR_RENDER_BLEND_MODE_NONE;
        wlr_render_pass_add_texture(pass, &paint);
        Require(wlr_render_pass_submit(pass), "Cannot submit presentation readback");
        auto *presented = wlr_texture_from_buffer(renderer, target->buffer);
        Require(presented, "Cannot import presentation readback");
        const wlr_texture_read_pixels_options options{
            .data = pixels.values.data(),
            .format = DRM_FORMAT_ABGR8888,
            .stride = std::uint32_t(pixels.width * 4),
            .dst_x = 0,
            .dst_y = 0,
            .src_box = {0, 0, pixels.width, pixels.height}};
        const bool read = wlr_texture_read_pixels(presented, &options);
        wlr_texture_destroy(presented);
        if (imported) {
            wlr_texture_destroy(texture);
        }
        Require(read, "GPU projection test readback failed");
        return pixels;
    }

    wl_display *server{}, *client{};
    wlr_backend *backend{};
    wlr_renderer *renderer{};
    wlr_allocator *allocator{};
    wlr_allocator *offscreen_allocator{};
    wlr_compositor *compositor{};
    wlr_scene *scene{};
    wlr_output *output{};
    wlr_scene_output *scene_output{};
    wlr_surface *source{};
    wlr_scene_surface *native{};
    wlr_xdg_surface base{};
    wlr_xdg_toplevel toplevel{};
    wm::WlrXdgView view;
    std::unique_ptr<wm::SurfaceProjection> projection;
    std::vector<std::unique_ptr<SharedBuffer>> buffers;
    wl_registry *registry{};
    wl_compositor *client_compositor{};
    wl_shm *shm{};
    wl_output *client_output{};
    wl_surface *surface{};
    wp_presentation *presentation{};
    unsigned enters{}, leaves{}, frames{}, presented{}, discarded{};
    int render_fd{-1};

private:
    void PrintRenderer()
    {
        const auto previous_display = eglGetCurrentDisplay();
        const auto previous_context = eglGetCurrentContext();
        const auto previous_draw = eglGetCurrentSurface(EGL_DRAW);
        const auto previous_read = eglGetCurrentSurface(EGL_READ);
        auto *egl = wlr_gles2_renderer_get_egl(renderer);
        const auto display = wlr_egl_get_display(egl);
        Require(eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, wlr_egl_get_context(egl)),
                "Cannot query the real GPU renderer");
        const auto *name = glGetString(GL_RENDERER);
        std::printf("WM projection GL_RENDERER=%s\n",
                    name ? reinterpret_cast<const char *>(name) : "<unavailable>");
        if (previous_display != EGL_NO_DISPLAY) {
            eglMakeCurrent(previous_display, previous_draw, previous_read, previous_context);
        } else {
            eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        }
        Require(name, "GL_RENDERER is unavailable");
    }

    static void NewSurface(wl_listener *listener, void *data)
    {
        reinterpret_cast<Listener *>(listener)->owner->source = static_cast<wlr_surface *>(data);
    }

    static void Done(void *data, wl_callback *callback, std::uint32_t)
    {
        *static_cast<bool *>(data) = true;
        wl_callback_destroy(callback);
    }

    static void FrameDone(void *data, wl_callback *callback, std::uint32_t)
    {
        ++static_cast<Fixture *>(data)->frames;
        wl_callback_destroy(callback);
    }

    static void PresentationClock(void *, wp_presentation *, std::uint32_t)
    {
    }

    static void PresentationOutput(void *, struct wp_presentation_feedback *, wl_output *)
    {
    }

    static void Presented(void *data, struct wp_presentation_feedback *feedback, std::uint32_t,
                          std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t,
                          std::uint32_t)
    {
        ++static_cast<Fixture *>(data)->presented;
        wp_presentation_feedback_destroy(feedback);
    }

    static void Discarded(void *data, struct wp_presentation_feedback *feedback)
    {
        ++static_cast<Fixture *>(data)->discarded;
        wp_presentation_feedback_destroy(feedback);
    }

    static void Enter(void *data, wl_surface *, wl_output *)
    {
        ++static_cast<Fixture *>(data)->enters;
    }

    static void Leave(void *data, wl_surface *, wl_output *)
    {
        ++static_cast<Fixture *>(data)->leaves;
    }

    static void PreferredScale(void *, wl_surface *, std::int32_t)
    {
    }

    static void PreferredTransform(void *, wl_surface *, std::uint32_t)
    {
    }

    static void Geometry(void *, wl_output *, std::int32_t, std::int32_t, std::int32_t,
                         std::int32_t, std::int32_t, const char *, const char *, std::int32_t)
    {
    }

    static void Mode(void *, wl_output *, std::uint32_t, std::int32_t, std::int32_t, std::int32_t)
    {
    }

    static void OutputDone(void *, wl_output *)
    {
    }

    static void Scale(void *, wl_output *, std::int32_t)
    {
    }

    static void Name(void *, wl_output *, const char *)
    {
    }

    static void Description(void *, wl_output *, const char *)
    {
    }

    static void GlobalRemove(void *, wl_registry *, std::uint32_t)
    {
    }

    static void Global(void *data, wl_registry *registry, std::uint32_t name, const char *interface,
                       std::uint32_t version)
    {
        auto &f = *static_cast<Fixture *>(data);
        if (std::strcmp(interface, wl_compositor_interface.name) == 0) {
            f.client_compositor = static_cast<wl_compositor *>(
                wl_registry_bind(registry, name, &wl_compositor_interface, std::min(version, 5u)));
        } else if (std::strcmp(interface, wl_shm_interface.name) == 0) {
            f.shm = static_cast<wl_shm *>(wl_registry_bind(registry, name, &wl_shm_interface, 1));
        } else if (std::strcmp(interface, wl_output_interface.name) == 0) {
            f.client_output = static_cast<wl_output *>(
                wl_registry_bind(registry, name, &wl_output_interface, std::min(version, 4u)));
            static constexpr wl_output_listener events{Geometry, Mode, OutputDone,
                                                       Scale,    Name, Description};
            wl_output_add_listener(f.client_output, &events, &f);
        } else if (std::strcmp(interface, wp_presentation_interface.name) == 0) {
            f.presentation = static_cast<wp_presentation *>(
                wl_registry_bind(registry, name, &wp_presentation_interface, 1));
            static constexpr wp_presentation_listener events{PresentationClock};
            wp_presentation_add_listener(f.presentation, &events, &f);
        }
    }
};

void CheckProjection()
{
    Fixture f;
    wm::SurfaceProjectionPose folded;
    folded.plane.origin_y = 1;
    folded.projection = {35, 256};
    wm::SurfaceProjectionPose open;
    open.plane.origin_y = 1;
    open.projection.distance = 256;
    const contracts::MotionTransition slow{"probe", 2000, contracts::MotionEasing::Linear};
    const contracts::MotionTransition instant{"probe", 0, contracts::MotionEasing::Linear};
    f.projection = std::make_unique<wm::SurfaceProjection>(f.renderer, f.offscreen_allocator);
    Require(f.projection->Start(&f.view, nullptr, folded, open, slow), "Cannot begin projection");
    f.RequestFrame();
    Require(!f.Render() && !f.projection->Finished(), "Opening completed before its duration");
    const auto red = f.Read();
    Require(red.Center()[0] > 245 && red.Center()[2] < 8 && red.Center()[3] > 245,
            "Projected source red pixels are wrong");
    Require(red.values.front()[3] < 8, "Perspective trapezoid lost its transparent corner");
    Require(f.enters == 1 && f.leaves == 0 && f.frames == 1,
            "Projection changed output visibility or stalled the first frame callback");
    Require(f.native->buffer->node.enabled && f.native->buffer->opacity == 0,
            "Native source leaf must stay enabled and transparent");

    for (unsigned frame = 2; frame <= 4; ++frame) {
        f.RequestFrame();
        Require(f.projection->NeedsFrame(), "Callback-only source commit did not wake projection");
        f.Render();
        Require(f.frames == frame && f.enters == 1 && f.leaves == 0,
                "Callback/visibility did not survive successive projected frames");
    }
    const auto feedback_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (f.presented < 4 && std::chrono::steady_clock::now() < feedback_deadline) {
        f.Sync();
    }
    Require(f.presented == 4 && f.discarded == 0,
            "Projected source lost real output presentation feedback");
    f.Repaint(0xFF0000FF);
    f.Render();
    const auto blue = f.Read();
    Require(blue.Center()[2] > 245 && blue.Center()[0] < 8,
            "Projection froze the old client texture instead of adopting newest pixels");

    const auto adopted = f.projection->SubmittedPose();
    Require(f.projection->Retarget(open, instant), "Cannot retarget projection to terminal");
    f.projection->RestoreNative();
    Require(f.projection->Prepare(nullptr), "Cannot prepare terminal candidate");
    Require(!f.projection->SubmittedFrame(false) && f.projection->SubmittedPose() == adopted &&
                f.projection->NeedsFrame(),
            "Failed output adopted candidate pose or lost retry demand");
    Require(f.Render() && f.projection->Finished() && !f.projection->NeedsFrame(),
            "Successful terminal output did not settle projection");
    const float green[4]{0, 1, 0, 1};
    auto *overlay = wlr_scene_rect_create(f.view.scene_tree, 40, 40, green);
    Require(overlay, "Cannot create an overlapping source group layer");
    wlr_scene_node_set_position(&overlay->node, 44, 28);
    auto translucent = open;
    translucent.plane.opacity = .5;
    Require(f.projection->Retarget(translucent, instant) && f.Render(),
            "Cannot submit whole group opacity");
    const auto group = f.Read();
    Require(group.Center()[0] < 8 && group.Center()[1] >= 126 && group.Center()[1] <= 129 &&
                group.Center()[2] < 8 && group.Center()[3] >= 126 && group.Center()[3] <= 129,
            "Window opacity was applied to overlapping leaves instead of the composed group");
    wlr_scene_node_reparent(&overlay->node, &f.scene->tree);
    Require(f.Render() && overlay->node.enabled,
            "Reparented leaf retained projection-owned hidden state");
    wlr_scene_node_destroy(&overlay->node);
    Require(f.projection->Retarget(open, instant) && f.Render(),
            "Cannot restore opaque window endpoint");
    const auto allocations = f.projection->Counters().allocations;
    const auto group_passes = f.projection->Counters().group_passes;
    const auto stable_pixels = f.Read();
    const auto project_passes = f.projection->Counters().projection_passes;
    for (int i = 0; i < 12; ++i) {
        f.RequestFrame();
        Require(f.Render(), "Stable pooled projection failed");
        Require(f.Read().values == stable_pixels.values, "Pooled target retained stale pixels");
    }
    Require(f.projection->Counters().projection_passes == project_passes,
            "Axis-aligned presentation still renders an intermediate target");
    Require(f.projection->Counters().group_passes == group_passes,
            "Callback-only frames recaptured unchanged group pixels");
    Require(f.projection->Counters().allocations - allocations <= 8,
            "Stable projection still allocates targets per frame");
    double sx{}, sy{};
    Require(f.projection->Hit(80, 70, sx, sy) == f.source && sx == 32 && sy == 30,
            "Settled projection input does not use the successful pose");
    Require(f.projection->Retarget(folded, slow), "Cannot interrupt settled projection");
    f.Render();
    f.Sync();
    Require(f.enters == 1 && f.leaves == 0,
            "Projection changed source output visibility before resource fallback");

    // Rect creation updates occlusion immediately: position its empty parent first.
    auto *oversized_tree = wlr_scene_tree_create(f.view.scene_tree);
    Require(oversized_tree, "Cannot create resource fallback fixture parent");
    wlr_scene_node_set_position(&oversized_tree->node, 200, 0);
    auto *oversized = wlr_scene_rect_create(oversized_tree, 3000, 1500, green);
    Require(oversized, "Cannot create bounded-resource fallback fixture");
    f.Sync();
    Require(f.enters == 1 && f.leaves == 0,
            "Resource fallback fixture occluded the source surface");

    f.projection->RestoreNative();
    Require(!f.projection->Prepare(nullptr) && f.native->buffer->opacity == 1,
            "Unsupported source extent did not safely restore native presentation");
    wlr_scene_node_destroy(&oversized_tree->node);
    f.Sync();
    Require(f.enters == 1 && f.leaves == 0, "Resource fallback changed source output visibility");

    PrintWork("live", f.projection->Counters());
    f.projection.reset();
    Require(f.native->buffer->node.enabled && f.native->buffer->opacity == 1,
            "Cancelling projection did not restore native source presentation");
    f.Sync();
    Require(f.enters == 1 && f.leaves == 0, "Cancellation changed source output visibility");

    unsigned reopen_allocations{};
    for (int cycle = 0; cycle < 100; ++cycle) {
        f.projection = std::make_unique<wm::SurfaceProjection>(f.renderer, f.offscreen_allocator);
        Require(f.projection->Start(&f.view, nullptr, open, open, slow),
                "Cross-lifetime projection failed");
        f.Render();
        Require(f.Read().values == stable_pixels.values,
                "Reopened projection reused another presentation's content");
        if (cycle >= 4) {
            reopen_allocations += f.projection->Counters().allocations;
        }
        f.projection.reset();
    }
    Require(reopen_allocations == 0, "Warm reopen still allocated projection storage");

    f.projection = std::make_unique<wm::SurfaceProjection>(f.renderer, f.offscreen_allocator);
    Require(f.projection->Start(&f.view, nullptr, open, open, slow),
            "Cannot prepare exit snapshot");
    f.Render();
    f.projection->Freeze();
    wl_surface_attach(f.surface, nullptr, 0, 0);
    wl_surface_commit(f.surface);
    f.Sync();
    wlr_surface_unmap(f.source);
    f.view.mapped = false;
    auto closed = folded;
    closed.plane.opacity = 0;
    Require(f.projection->Retarget(closed, instant) && !f.projection->View(),
            "Detached source did not retain an exit presentation");
    Require(f.Render(), "Frozen exit did not submit its terminal state");
    const auto hidden = f.Read();
    Require(std::all_of(hidden.values.begin(), hidden.values.end(),
                        [](const auto &pixel) { return pixel[3] == 0; }),
            "Frozen exit terminal retained visible pixels");
    PrintWork("frozen", f.projection->Counters());
}

Pixels ReadCanvas(Fixture &f, wlr_scene_buffer *proxy)
{
    wm::projection_detail::TargetPool pool;
    bool allocated{};
    auto target = pool.Acquire(f.renderer, f.offscreen_allocator, 256, 256, false, allocated);
    Require(bool(target), "Cannot allocate affine comparison canvas");
    auto *texture = wlr_texture_from_buffer(f.renderer, proxy->buffer);
    Require(texture, "Cannot import affine comparison source");
    auto *pass = wlr_renderer_begin_buffer_pass(f.renderer, target->buffer, nullptr);
    Require(pass, "Cannot begin affine comparison");
    wlr_render_rect_options clear{};
    clear.box = {0, 0, 256, 256};
    clear.blend_mode = WLR_RENDER_BLEND_MODE_NONE;
    wlr_render_pass_add_rect(pass, &clear);
    wlr_render_texture_options paint{};
    paint.texture = texture;
    paint.src_box = proxy->src_box;
    paint.dst_box = {proxy->node.x, proxy->node.y, proxy->dst_width, proxy->dst_height};
    paint.alpha = &proxy->opacity;
    wlr_render_pass_add_texture(pass, &paint);
    Require(wlr_render_pass_submit(pass), "Cannot submit affine comparison");
    wlr_texture_destroy(texture);
    auto *result = wlr_texture_from_buffer(f.renderer, target->buffer);
    Require(result, "Cannot import affine comparison canvas");
    Pixels pixels{256, 256, {}};
    pixels.values.resize(256 * 256);
    const wlr_texture_read_pixels_options options{.data = pixels.values.data(),
                                                  .format = DRM_FORMAT_ABGR8888,
                                                  .stride = 256 * 4,
                                                  .dst_x = 0,
                                                  .dst_y = 0,
                                                  .src_box = {0, 0, 256, 256}};
    Require(wlr_texture_read_pixels(result, &options), "Cannot read affine comparison");
    wlr_texture_destroy(result);
    return pixels;
}

void CheckAffinePixels()
{
    Fixture f;
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) {
            const float color[4]{float(x % 2) * .5f, float(y % 2) * .5f, .25f, .5f};
            auto *tile = wlr_scene_rect_create(f.view.scene_tree, 7, 7, color);
            Require(tile, "Cannot create affine sample pattern");
            wlr_scene_node_set_position(&tile->node, x * 8, y * 8);
        }
    }
    wm::SurfaceProjection::Impl state(f.renderer, f.offscreen_allocator);
    Require(state.Initialize(), "Cannot initialize reference projection");
    state.proxy = wlr_scene_buffer_create(&f.scene->tree, nullptr);
    Require(state.proxy, "Cannot create affine proxy");
    wm::projection_detail::Capture capture;
    capture.renderer = f.renderer;
    Require(capture.Visit(&f.view.scene_tree->node, 0, 0, true) && state.Group(capture),
            "Cannot group affine sample pattern");
    state.source_bounds = capture.bounds;
    unsigned cases{}, fallbacks{};
    for (double scale : {.5, .73, .98, 1.0, 1.2}) {
        for (double shift : {-.23, 0.0, .17, .33}) {
            contracts::ProjectiveTransform matrix;
            matrix.values = {scale, 0, shift, 0, scale, shift, 0, 0, 1};
            const auto bounds = contracts::MapProjectiveBounds(matrix, capture.bounds);
            Require(bool(bounds), "Cannot map affine sample");
            for (float opacity : {1.f, .5f, 0.f}) {
                state.candidate.plane.opacity = opacity;
                Require(state.Project(matrix, wm::projection_detail::Rounded(*bounds)),
                        "Reference Project failed");
                const auto expected = ReadCanvas(f, state.proxy);
                if (!state.PresentAffine(matrix)) {
                    ++fallbacks;
                    continue;
                }
                const auto actual = ReadCanvas(f, state.proxy);
                int maximum{};
                for (std::size_t i = 0; i < expected.values.size(); ++i) {
                    for (int channel = 0; channel < 4; ++channel) {
                        maximum = std::max(maximum, std::abs(int(expected.values[i][channel]) -
                                                             int(actual.values[i][channel])));
                    }
                }
                if (maximum > 2) {
                    std::fprintf(stderr, "Affine mismatch scale=%g shift=%g alpha=%g max=%d\n",
                                 scale, shift, opacity, maximum);
                }
                Require(maximum <= 2, "Affine coverage/sampling differs from Project");
                ++cases;
            }
        }
    }
    contracts::ProjectiveTransform edge;
    edge.values = {1, 0, .5, 0, 1, 0, 0, 0, 1};
    Require(!state.PresentAffine(edge), "Ambiguous half-pixel edge did not fall back");
    edge.values[6] = .01;
    Require(!state.PresentAffine(edge), "Perspective did not fall back");
    Require(cases >= 6 && fallbacks > 0, "Affine test did not cover both paths");
    std::printf("Affine whole-canvas comparisons: %u; safe fallbacks: %u\n", cases, fallbacks);
}

void CheckPoolLifetimes()
{
    Fixture f;
    using wm::projection_detail::Buffer;
    using wm::projection_detail::TargetPool;
    bool allocated{};
    std::unique_ptr<Buffer> held;
    {
        TargetPool pool;
        held = pool.Acquire(f.renderer, f.allocator, 73, 57, false, allocated);
        Require(held && allocated, "Initial pool allocation failed");
        pool.Submitted(held->buffer);
    }
    TargetPool borrowed;
    auto next = borrowed.Acquire(f.renderer, f.allocator, 73, 57, false, allocated);
    Require(next && next->buffer != held->buffer, "Borrower overwrote a locked old buffer");
    borrowed.Submitted(next->buffer);
    held.reset();
    auto reused = borrowed.Acquire(f.renderer, f.allocator, 73, 57, false, allocated);
    Require(reused && !allocated, "Released cross-lifetime slot was not reused");
    reused.reset();
    next.reset();

    // Exceed the idle entry limit with distinct exact dimensions; LRU eviction
    // must reclaim idle storage, without invalidating the active borrower.
    for (int i = 0; i < 40; ++i) {
        TargetPool pool;
        auto lease = pool.Acquire(f.renderer, f.allocator, 80 + i, 64, false, allocated);
        Require(bool(lease), "Idle LRU did not make room for a new pool");
    }
    auto active = borrowed.Acquire(f.renderer, f.allocator, 73, 57, false, allocated);
    Require(active && !allocated, "Idle eviction destroyed an active pool");
    active.reset();
    wl_signal_emit_mutable(&f.renderer->events.lost, nullptr);
    Require(!borrowed.Acquire(f.renderer, f.allocator, 73, 57, false, allocated),
            "Renderer loss left an active pool usable");
}
} // namespace

int main()
{
    if (access("/dev/dri/renderD128", R_OK | W_OK) != 0) {
        std::puts("SKIP: real GPU render node is unavailable");
        return 77;
    }
    try {
        CheckProjection();
        CheckAffinePixels();
        CheckPoolLifetimes();
    } catch (const std::exception &error) {
        std::fprintf(stderr, "WM projection GPU test: %s\n", error.what());
        return 1;
    }
}
