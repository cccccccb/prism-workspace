#pragma once

#include "prism/animation/timeline.hpp"
#include "prism/wm/surface_effects.hpp"
#include "prism/wm/xdg_view.hpp"
#include "wlr_server_popup_p.hpp"
#include "wlr_surface_projection.hpp"

extern "C" {
#include <drm_fourcc.h>
#include <wlr/render/allocator.h>
#include <wlr/render/drm_format_set.h>
#include <wlr/render/egl.h>
#include <wlr/render/gles2.h>
#include <wlr/render/pass.h>
#include <wlr/render/swapchain.h>
#include <wlr/render/wlr_texture.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_presentation_time.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/util/transform.h>
}
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

namespace prism::wm::projection_detail {

struct ContextScope {
    EGLDisplay old_display{eglGetCurrentDisplay()};
    EGLContext old_context{eglGetCurrentContext()};
    EGLSurface old_draw{eglGetCurrentSurface(EGL_DRAW)};
    EGLSurface old_read{eglGetCurrentSurface(EGL_READ)};
    EGLDisplay display{};
    bool current{};
    explicit ContextScope(wlr_renderer *);
    ~ContextScope();
};

struct Buffer {
    wlr_buffer *buffer{};
    wlr_texture *texture{};
    bool leased{};
    ~Buffer();
};

class TargetPool {
public:
    TargetPool();
    ~TargetPool();
    TargetPool(const TargetPool &) = delete;
    TargetPool &operator=(const TargetPool &) = delete;
    std::unique_ptr<Buffer> Acquire(wlr_renderer *, wlr_allocator *, int width, int height,
                                    bool capacity, bool &allocated);
    void Submitted(wlr_buffer *);

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

struct Leaf {
    wlr_buffer *buffer{};
    wlr_texture *texture{};
    bool owned_texture{}, rectangle{};
    wlr_box box{};
    wlr_fbox source{};
    wl_output_transform transform{};
    wlr_scale_filter_mode filter{};
    float opacity{1};
    std::array<float, 4> color{};
    wlr_surface *surface{};
    wlr_scene_node *node{};
    ~Leaf();
};

struct ContentKey {
    wlr_scene_node *node{};
    wlr_buffer *buffer{};
    wlr_surface *surface{};
    std::array<double, 9> geometry{};
    std::array<float, 4> color{};
    wl_output_transform transform{};
    wlr_scale_filter_mode filter{};
    std::uint64_t material_revision{};
    bool rectangle{};
    bool operator==(const ContentKey &) const = default;
};

struct LogicalNode {
    wlr_scene_node *node{};
    bool enabled{};
    float opacity{1};
};

struct Capture {
    wlr_renderer *renderer{};
    std::vector<LogicalNode> logical;
    bool Enabled(wlr_scene_node *) const;
    float Opacity(wlr_scene_buffer *) const;
    std::vector<std::unique_ptr<Leaf>> leaves;
    contracts::LogicalRect bounds{};
    unsigned nodes{};
    bool Visit(wlr_scene_node *, int x, int y, bool root = false);
    bool Add(wlr_scene_node *, int x, int y);
};

struct ProgramHandle {
    GLuint program{};
    GLint image_location{-1};
    GLint opacity_location{-1};
    GLint source_box_location{-1};
    GLint output_box_location{-1};
    GLint projection_location{-1};
};

ProgramHandle AcquireProgram(wlr_renderer *renderer);
bool Bounded(contracts::LogicalRect) noexcept;
contracts::LogicalRect Rounded(contracts::LogicalRect) noexcept;
void GlobalPosition(wlr_scene_node *, int &x, int &y);
bool RejectInput(wlr_scene_buffer *, double *, double *);

} // namespace prism::wm::projection_detail

namespace prism::wm {

struct SurfaceProjection::Impl {
    struct Node {
        enum class Kind { Hidden, Transparent, Watch };

        struct Listener {
            wl_listener listener{};
            Node *node{};
        } destroy;

        Impl *owner{};
        wlr_scene_node *node{};
        bool enabled{};
        Kind kind{Kind::Hidden};
        float opacity{1};
        Node(Impl *, wlr_scene_node *, Kind = Kind::Hidden);
        ~Node();
        static void Gone(wl_listener *, void *);
    };

    struct Surface {
        struct Listener {
            wl_listener listener{};
            Surface *surface{};
        } commit, destroy;

        Impl *owner{};
        wlr_surface *surface{};
        Surface(Impl *, wlr_surface *);
        ~Surface();
        static void Commit(wl_listener *, void *);
        static void Gone(wl_listener *, void *);
    };

    struct Listener {
        wl_listener listener{};
        Impl *owner{};
    } output_enter, output_leave, output_sample, frame_done, proxy_destroy;

    wlr_renderer *renderer{};
    wlr_allocator *allocator{};
    double render_scale{1.0};
    double source_scale{1.0};
    wlr_scene_buffer *proxy{};
    WlrXdgView *view{};
    WlrXdgPopup *popup{};
    std::vector<std::unique_ptr<Node>> hidden;
    std::vector<std::unique_ptr<Surface>> surfaces;
    std::vector<wlr_scene_output *> outputs;
    std::vector<projection_detail::ContentKey> content_keys, pending_content_keys;
    bool content_dirty{true};
    projection_detail::TargetPool group_pool, project_pool;
    std::unique_ptr<projection_detail::Buffer> source, result;
    animation::SystemAnimationClock clock;
    animation::ScalarTimeline timeline{clock};
    SurfaceProjectionPose from, target, candidate, submitted;
    animation::MotionState candidate_state{animation::MotionState::Idle};
    animation::MotionState submitted_state{animation::MotionState::Idle};
    contracts::LogicalRect source_bounds, window_bounds;
    contracts::LogicalRect source_geometry, submitted_window, submitted_geometry;
    GLuint program{};
    GLint image_location{-1};
    GLint opacity_location{-1};
    GLint source_box_location{-1};
    GLint output_box_location{-1};
    GLint projection_location{-1};

    bool dirty{true}, retry{}, prepared{}, sampled{}, frozen{}, native_restored{true};
    WorkCounters counters;

    Impl(wlr_renderer *, wlr_allocator *, double scale = 1.0);
    ~Impl();
    bool Initialize();
    bool AttachProxy(wlr_scene_tree *parent, wlr_scene_node *below, SurfaceProjectionPose from_pose,
                     SurfaceProjectionPose target_pose, contracts::LogicalRect bounds);
    bool BeginTimeline(const contracts::MotionTransition &spec);
    bool BeginFrozenExit(SurfaceEffects *effects, const contracts::MotionTransition &spec);
    wlr_surface *TargetSurface() const noexcept;
    wlr_scene_tree *TargetTree() const noexcept;
    wlr_xdg_surface *TargetXdgSurface() const noexcept;
    contracts::LogicalRect TargetWindowBounds() const noexcept;
    std::unique_ptr<projection_detail::Buffer> Allocate(int width, int height,
                                                        bool project = false);
    bool Capture(SurfaceEffects *);
    bool Group(projection_detail::Capture &);
    bool GroupIfChanged(projection_detail::Capture &, SurfaceEffects *);
    bool Project(const contracts::ProjectiveTransform &, contracts::LogicalRect bounds);
    bool PresentAffine(const contracts::ProjectiveTransform &);
    void Restore();
    void Hide();
    void Observe(const projection_detail::Capture &);
    void Wake();
    void Detach();
    void Connect(Listener &, wl_signal *, wl_notify_func_t);
    static void Enter(wl_listener *, void *);
    static void Leave(wl_listener *, void *);
    static void Sample(wl_listener *, void *);
    static void Frame(wl_listener *, void *);
    static void ProxyGone(wl_listener *, void *);
};

} // namespace prism::wm
