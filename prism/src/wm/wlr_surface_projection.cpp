#include "wlr_surface_projection_p.hpp"

namespace prism::wm {
namespace {
animation::DurationSpec Duration(const contracts::MotionTransition &spec)
{
    return {std::uint64_t(spec.duration_ms) * 1'000'000, 0,
            static_cast<animation::Easing>(spec.easing)};
}

struct SurfaceOffset {
    wlr_surface *wanted{};
    int x{}, y{};
    bool found{};

    static void Visit(wlr_surface *surface, int x, int y, void *data)
    {
        auto &offset = *static_cast<SurfaceOffset *>(data);
        if (surface == offset.wanted) {
            offset.x = x;
            offset.y = y;
            offset.found = true;
        }
    }
};

} // namespace

void SurfaceProjection::Impl::Connect(Listener &listener, wl_signal *signal,
                                      wl_notify_func_t notify)
{
    listener.owner = this;
    listener.listener.notify = notify;
    wl_signal_add(signal, &listener.listener);
}

SurfaceProjection::Impl::Impl(wlr_renderer *r, wlr_allocator *a) : renderer(r), allocator(a)
{
    wl_list_init(&output_enter.listener.link);
    wl_list_init(&output_leave.listener.link);
    wl_list_init(&output_sample.listener.link);
    wl_list_init(&frame_done.listener.link);
    wl_list_init(&proxy_destroy.listener.link);
}

SurfaceProjection::Impl::~Impl()
{
    Restore();
    Detach();
    if (proxy) {
        wlr_scene_node_destroy(&proxy->node);
    }
    wl_list_remove(&output_enter.listener.link);
    wl_list_remove(&output_leave.listener.link);
    wl_list_remove(&output_sample.listener.link);
    wl_list_remove(&frame_done.listener.link);
    wl_list_remove(&proxy_destroy.listener.link);

    if (program) {
        projection_detail::ContextScope context(renderer);
        if (context.current) {
            glDeleteProgram(program);
        }
    }
}

SurfaceProjection::SurfaceProjection(wlr_renderer *renderer, wlr_allocator *allocator)
    : impl_(std::make_unique<Impl>(renderer, allocator))
{
}

SurfaceProjection::~SurfaceProjection() = default;

bool SurfaceProjection::Start(WlrXdgView *view, SurfaceEffects *, SurfaceProjectionPose from,
                              SurfaceProjectionPose target, const contracts::MotionTransition &spec)
{
    auto &s = *impl_;
    if (s.view || s.proxy || !view || !view->mapped || !view->visible || !view->scene_tree ||
        !view->scene_tree->node.parent || !view->toplevel || !view->toplevel->base ||
        !view->toplevel->base->surface || !view->toplevel->base->surface->buffer ||
        !ValidSurfaceProjectionPose(from) || !ValidSurfaceProjectionPose(target) ||
        !spec.duration_ms || !s.Initialize()) {
        return false;
    }

    s.view = view;
    s.from = s.submitted = from;
    s.target = target;
    s.window_bounds = {double(view->x), double(view->y), double(view->width), double(view->height)};
    s.proxy = wlr_scene_buffer_create(view->scene_tree->node.parent, nullptr);
    if (!s.proxy) {
        s.view = nullptr;
        return false;
    }
    s.proxy->point_accepts_input = projection_detail::RejectInput;
    wlr_scene_node_place_above(&s.proxy->node, &view->scene_tree->node);
    s.Connect(s.output_enter, &s.proxy->events.output_enter, Impl::Enter);
    s.Connect(s.output_leave, &s.proxy->events.output_leave, Impl::Leave);
    s.Connect(s.output_sample, &s.proxy->events.output_sample, Impl::Sample);
    s.Connect(s.frame_done, &s.proxy->events.frame_done, Impl::Frame);
    s.Connect(s.proxy_destroy, &s.proxy->node.events.destroy, Impl::ProxyGone);
    s.timeline.StartDurationAt(0, 1, Duration(spec), s.clock.NowNs());
    s.submitted_state = animation::MotionState::Running;
    s.dirty = true;
    return true;
}

bool SurfaceProjection::Retarget(SurfaceProjectionPose target,
                                 const contracts::MotionTransition &spec)
{
    auto &s = *impl_;
    if (!s.source || !s.proxy || !ValidSurfaceProjectionPose(target)) {
        return false;
    }

    s.from = s.submitted;
    s.target = target;
    s.prepared = false;
    s.sampled = false;
    s.submitted_state = animation::MotionState::Running;
    s.dirty = true;
    return s.timeline.RestartDurationAt(0, 1, Duration(spec), s.clock.NowNs()).accepted;
}

void SurfaceProjection::Freeze()
{
    auto &s = *impl_;
    s.Restore();
    s.Detach();
    s.view = nullptr;
    s.frozen = true;
    if (s.proxy && s.proxy->buffer) {
        wlr_scene_node_set_enabled(&s.proxy->node, true);
    }
}

void SurfaceProjection::RestoreNative()
{
    if (impl_->view) {
        impl_->Restore();
    }
}

bool SurfaceProjection::Prepare(SurfaceEffects *effects)
{
    auto &s = *impl_;
    if (!s.proxy || (!s.view && !s.frozen)) {
        return false;
    }
    if (s.view && (!s.view->mapped || !s.view->visible)) {
        s.Restore();
        return false;
    }

    if (s.view) {
        s.window_bounds = {double(s.view->x), double(s.view->y), double(s.view->width),
                           double(s.view->height)};
        if (!s.Capture(effects)) {
            ++s.counters.failures;
            s.Restore();
            return false;
        }
    }
    const auto sample = s.timeline.SampleAt(s.clock.NowNs());
    s.candidate = MixSurfaceProjectionPose(s.from, s.target, sample.value);
    s.candidate_state = sample.state;
    const auto transform = SurfaceProjectionTransform(s.candidate, s.window_bounds);
    const auto mapped =
        transform ? contracts::MapProjectiveBounds(*transform, s.source_bounds) : std::nullopt;
    if (!mapped || !projection_detail::Bounded(projection_detail::Rounded(*mapped)) ||
        (!s.PresentAffine(*transform) &&
         !s.Project(*transform, projection_detail::Rounded(*mapped)))) {
        ++s.counters.failures;
        s.Restore();
        return false;
    }

    s.Hide();
    s.prepared = true;
    s.sampled = false;
    s.dirty = false;
    return true;
}

bool SurfaceProjection::SubmittedFrame(bool success)
{
    auto &s = *impl_;
    if (!s.prepared) {
        return Finished();
    }
    s.retry = !success;
    if (!success) {
        return false;
    }
    if (!s.sampled) {
        return Finished();
    }

    s.submitted = s.candidate;
    s.submitted_state = s.candidate_state;
    s.submitted_window = s.window_bounds;
    s.submitted_geometry = s.source_geometry;
    s.prepared = false;
    return Finished();
}

bool SurfaceProjection::NeedsFrame() const noexcept
{
    return impl_->timeline.State() == animation::MotionState::Running || impl_->retry ||
           impl_->dirty;
}

bool SurfaceProjection::Finished() const noexcept
{
    return impl_->submitted_state == animation::MotionState::Finished;
}

WlrXdgView *SurfaceProjection::View() const noexcept
{
    return impl_->view;
}

SurfaceProjectionPose SurfaceProjection::SubmittedPose() const noexcept
{
    return impl_->submitted;
}

bool SurfaceProjection::OwnsNode(const wlr_scene_node *node) const noexcept
{
    return impl_->proxy &&
           (node == &impl_->proxy->node || (impl_->view && node == &impl_->view->scene_tree->node));
}

wlr_surface *SurfaceProjection::Hit(double x, double y, double &sx, double &sy) const
{
    const auto &s = *impl_;
    if (!s.view || !s.view->mapped || !s.view->visible || !Finished()) {
        return nullptr;
    }

    const auto transform = SurfaceProjectionTransform(s.submitted, s.submitted_window);
    const auto local =
        transform ? contracts::UnmapProjectivePoint(*transform, {x, y}) : std::nullopt;
    if (!local) {
        return nullptr;
    }
    return wlr_surface_surface_at(
        s.view->toplevel->base->surface, local->x - s.submitted_window.x + s.submitted_geometry.x,
        local->y - s.submitted_window.y + s.submitted_geometry.y, &sx, &sy);
}

bool SurfaceProjection::Position(wlr_surface *surface, double x, double y, double &sx,
                                 double &sy) const
{
    const auto &s = *impl_;
    if (!s.view || !surface || !surface->mapped || !Finished()) {
        return false;
    }

    SurfaceOffset offset{surface};
    wlr_surface_for_each_surface(s.view->toplevel->base->surface, SurfaceOffset::Visit, &offset);
    const auto transform = SurfaceProjectionTransform(s.submitted, s.submitted_window);
    const auto local =
        transform ? contracts::UnmapProjectivePoint(*transform, {x, y}) : std::nullopt;
    if (!offset.found || !local) {
        return false;
    }
    sx = local->x - s.submitted_window.x + s.submitted_geometry.x - offset.x;
    sy = local->y - s.submitted_window.y + s.submitted_geometry.y - offset.y;
    return true;
}

const SurfaceProjection::WorkCounters &SurfaceProjection::Counters() const noexcept
{
    return impl_->counters;
}

} // namespace prism::wm
