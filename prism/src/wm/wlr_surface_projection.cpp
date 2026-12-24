#include "prism/animation/motion_adapter.hpp"
#include "wlr_surface_projection_p.hpp"

namespace prism::wm {
namespace {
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

std::array<double, 5> PoseDelta(const SurfaceProjectionPose &a,
                                const SurfaceProjectionPose &b) noexcept
{
    return {
        b.plane.translate_x - a.plane.translate_x,
        b.plane.translate_y - a.plane.translate_y,
        (b.plane.scale - a.plane.scale) * 100.0,
        (b.plane.opacity - a.plane.opacity) * 100.0,
        b.projection.rotate_x_degrees - a.projection.rotate_x_degrees,
    };
}

} // namespace

void SurfaceProjection::Impl::Connect(Listener &listener, wl_signal *signal,
                                      wl_notify_func_t notify)
{
    listener.owner = this;
    listener.listener.notify = notify;
    wl_signal_add(signal, &listener.listener);
}

SurfaceProjection::Impl::Impl(wlr_renderer *r, wlr_allocator *a, double scale)
    : renderer(r), allocator(a),
      render_scale(std::isfinite(scale) ? std::clamp(scale, 1.0, 4.0) : 1.0)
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
}

SurfaceProjection::SurfaceProjection(wlr_renderer *renderer, wlr_allocator *allocator,
                                     double render_scale)
    : impl_(std::make_unique<Impl>(renderer, allocator, render_scale))
{
}

SurfaceProjection::~SurfaceProjection() = default;

wlr_surface *SurfaceProjection::Impl::TargetSurface() const noexcept
{
    if (view && view->toplevel && view->toplevel->base) {
        return view->toplevel->base->surface;
    }
    if (popup && popup->native && popup->native->base) {
        return popup->native->base->surface;
    }
    return nullptr;
}

wlr_scene_tree *SurfaceProjection::Impl::TargetTree() const noexcept
{
    if (view) {
        return view->scene_tree;
    }
    if (popup) {
        return popup->tree;
    }
    return nullptr;
}

wlr_xdg_surface *SurfaceProjection::Impl::TargetXdgSurface() const noexcept
{
    if (view && view->toplevel) {
        return view->toplevel->base;
    }
    if (popup && popup->native) {
        return popup->native->base;
    }
    return nullptr;
}

contracts::LogicalRect SurfaceProjection::Impl::TargetWindowBounds() const noexcept
{
    if (view) {
        return {double(view->x), double(view->y), double(view->width), double(view->height)};
    }
    if (popup && popup->tree && popup->native && popup->native->base &&
        popup->native->base->surface) {
        int tx{}, ty{};
        projection_detail::GlobalPosition(&popup->tree->node, tx, ty);
        wlr_box geom{};
        wlr_xdg_surface_get_geometry(popup->native->base, &geom);
        const int w = geom.width > 0 ? geom.width : popup->native->base->surface->current.width;
        const int h = geom.height > 0 ? geom.height : popup->native->base->surface->current.height;
        return {double(tx), double(ty), double(std::max(1, w)), double(std::max(1, h))};
    }
    return {};
}

bool SurfaceProjection::Start(WlrXdgView *view, SurfaceEffects *, SurfaceProjectionPose from,
                              SurfaceProjectionPose target, const contracts::MotionTransition &spec)
{
    auto &s = *impl_;
    if (s.view || s.popup || s.proxy || !view || !view->mapped || !view->visible ||
        !view->scene_tree || !view->scene_tree->node.parent || !view->toplevel ||
        !view->toplevel->base || !view->toplevel->base->surface ||
        !view->toplevel->base->surface->buffer || !ValidSurfaceProjectionPose(from) ||
        !ValidSurfaceProjectionPose(target) || contracts::IsInstantTransition(spec) ||
        !s.Initialize()) {
        return false;
    }

    s.view = view;
    s.from = s.submitted = from;
    s.target = target;
    s.window_bounds = s.TargetWindowBounds();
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
    s.timeline.StartAt(0.0, 1.0, 0.0, animation::ToMotionSpec(spec), s.clock.NowNs());
    s.submitted_state = animation::MotionState::Running;
    s.dirty = true;
    return true;
}

bool SurfaceProjection::StartViewExit(WlrXdgView *view, SurfaceEffects *effects,
                                      SurfaceProjectionPose from, SurfaceProjectionPose target,
                                      const contracts::MotionTransition &spec,
                                      std::optional<contracts::LogicalRect> bounds_override)
{
    auto &s = *impl_;
    if (s.view || s.popup || s.proxy || !view || !view->mapped || !view->visible ||
        !view->scene_tree || !view->scene_tree->node.parent || !view->toplevel ||
        !view->toplevel->base || !view->toplevel->base->surface ||
        !view->toplevel->base->surface->buffer || !ValidSurfaceProjectionPose(from) ||
        !ValidSurfaceProjectionPose(target) || contracts::IsInstantTransition(spec) ||
        !s.Initialize()) {
        return false;
    }

    s.view = view;
    s.from = s.submitted = from;
    s.target = target;
    s.window_bounds = bounds_override.value_or(s.TargetWindowBounds());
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

    if (!s.Capture(effects)) {
        s.Restore();
        s.Detach();
        wlr_scene_node_destroy(&s.proxy->node);
        s.view = nullptr;
        return false;
    }

    s.timeline.StartAt(0.0, 1.0, 0.0, animation::ToMotionSpec(spec), s.clock.NowNs());
    s.submitted_state = animation::MotionState::Running;
    s.dirty = true;
    Freeze();
    return true;
}

bool SurfaceProjection::StartPopup(WlrXdgPopup *popup, SurfaceEffects *, SurfaceProjectionPose from,
                                   SurfaceProjectionPose target,
                                   const contracts::MotionTransition &spec)
{
    auto &s = *impl_;
    if (s.view || s.popup || s.proxy || !popup || !popup->tree || !popup->tree->node.parent ||
        !popup->owner || !popup->owner->scene_tree || !popup->native || !popup->native->base ||
        !popup->native->base->surface || !popup->native->base->surface->mapped ||
        !popup->native->base->surface->buffer || !ValidSurfaceProjectionPose(from) ||
        !ValidSurfaceProjectionPose(target) || contracts::IsInstantTransition(spec) ||
        !s.Initialize()) {
        return false;
    }

    s.popup = popup;
    s.from = s.submitted = from;
    s.target = target;
    s.window_bounds = s.TargetWindowBounds();
    s.proxy = wlr_scene_buffer_create(popup->tree->node.parent, nullptr);
    if (!s.proxy) {
        s.popup = nullptr;
        return false;
    }
    s.proxy->point_accepts_input = projection_detail::RejectInput;
    wlr_scene_node_place_above(&s.proxy->node, &popup->tree->node);
    s.Connect(s.output_enter, &s.proxy->events.output_enter, Impl::Enter);
    s.Connect(s.output_leave, &s.proxy->events.output_leave, Impl::Leave);
    s.Connect(s.output_sample, &s.proxy->events.output_sample, Impl::Sample);
    s.Connect(s.frame_done, &s.proxy->events.frame_done, Impl::Frame);
    s.Connect(s.proxy_destroy, &s.proxy->node.events.destroy, Impl::ProxyGone);
    s.timeline.StartAt(0.0, 1.0, 0.0, animation::ToMotionSpec(spec), s.clock.NowNs());
    s.submitted_state = animation::MotionState::Running;
    s.dirty = true;
    return true;
}

bool SurfaceProjection::StartPopupExit(WlrXdgPopup *popup, SurfaceEffects *effects,
                                       SurfaceProjectionPose from, SurfaceProjectionPose target,
                                       const contracts::MotionTransition &spec)
{
    auto &s = *impl_;
    if (s.view || s.popup || s.proxy || !popup || !popup->tree || !popup->tree->node.enabled ||
        !popup->owner || !popup->owner->scene_tree || !popup->native || !popup->native->base ||
        !popup->native->base->surface || !popup->native->base->surface->buffer ||
        !ValidSurfaceProjectionPose(from) || !ValidSurfaceProjectionPose(target) ||
        contracts::IsInstantTransition(spec) || !s.Initialize()) {
        return false;
    }

    s.popup = popup;
    s.from = s.submitted = from;
    s.target = target;
    s.window_bounds = s.TargetWindowBounds();
    s.proxy = wlr_scene_buffer_create(popup->tree->node.parent, nullptr);
    if (!s.proxy) {
        s.popup = nullptr;
        return false;
    }
    s.proxy->point_accepts_input = projection_detail::RejectInput;
    wlr_scene_node_place_above(&s.proxy->node, &popup->tree->node);
    s.Connect(s.output_enter, &s.proxy->events.output_enter, Impl::Enter);
    s.Connect(s.output_leave, &s.proxy->events.output_leave, Impl::Leave);
    s.Connect(s.output_sample, &s.proxy->events.output_sample, Impl::Sample);
    s.Connect(s.frame_done, &s.proxy->events.frame_done, Impl::Frame);
    s.Connect(s.proxy_destroy, &s.proxy->node.events.destroy, Impl::ProxyGone);

    if (!s.Capture(effects)) {
        s.Restore();
        s.Detach();
        wlr_scene_node_destroy(&s.proxy->node);
        s.popup = nullptr;
        return false;
    }

    s.timeline.StartAt(0.0, 1.0, 0.0, animation::ToMotionSpec(spec), s.clock.NowNs());
    s.submitted_state = animation::MotionState::Running;
    s.dirty = true;
    Freeze();
    return true;
}

bool SurfaceProjection::Retarget(SurfaceProjectionPose target,
                                 const contracts::MotionTransition &spec)
{
    auto &s = *impl_;
    if (!s.source || !s.proxy || !ValidSurfaceProjectionPose(target)) {
        return false;
    }

    const auto now = s.clock.NowNs();
    const auto live = s.timeline.SampleAt(now);
    const SurfaceProjectionPose current =
        (live.state == animation::MotionState::Running)
            ? MixSurfaceProjectionPose(s.from, s.target, live.value)
            : s.submitted;

    double initial_velocity = 0.0;
    if (live.state == animation::MotionState::Running && std::isfinite(live.velocity) &&
        std::abs(live.velocity) > 1e-6) {
        const auto d_old = PoseDelta(s.from, s.target);
        const auto d_new = PoseDelta(current, target);
        double dot_vn = 0.0;
        double dot_nn = 0.0;
        for (std::size_t i = 0; i < d_old.size(); ++i) {
            dot_vn += (d_old[i] * live.velocity) * d_new[i];
            dot_nn += d_new[i] * d_new[i];
        }
        if (dot_nn > 1e-6) {
            initial_velocity = std::clamp(dot_vn / dot_nn, -6.0, 6.0);
        }
    }

    s.from = s.submitted = current;
    s.target = target;
    s.prepared = false;
    s.sampled = false;
    s.submitted_state = animation::MotionState::Running;
    s.dirty = true;
    return s.timeline.RestartAt(0.0, 1.0, initial_velocity, animation::ToMotionSpec(spec), now)
        .accepted;
}

void SurfaceProjection::Freeze()
{
    auto &s = *impl_;
    if (s.popup && s.popup->owner && s.popup->owner->scene_tree && s.proxy &&
        s.proxy->node.parent && s.proxy->node.parent != s.popup->owner->scene_tree) {
        int gx{}, gy{}, ox{}, oy{};
        projection_detail::GlobalPosition(&s.proxy->node, gx, gy);
        projection_detail::GlobalPosition(&s.popup->owner->scene_tree->node, ox, oy);
        wlr_scene_node_reparent(&s.proxy->node, s.popup->owner->scene_tree);
        wlr_scene_node_set_position(&s.proxy->node, gx - ox, gy - oy);
        wlr_scene_node_raise_to_top(&s.proxy->node);
    }
    s.Restore();
    s.Detach();
    s.view = nullptr;
    s.popup = nullptr;
    s.frozen = true;
    if (s.proxy && s.proxy->buffer) {
        wlr_scene_node_set_enabled(&s.proxy->node, true);
    }
}

void SurfaceProjection::RestoreNative()
{
    if (impl_->view || impl_->popup) {
        impl_->Restore();
    }
}

bool SurfaceProjection::Prepare(SurfaceEffects *effects)
{
    auto &s = *impl_;
    if (!s.proxy || (!s.view && !s.popup && !s.frozen)) {
        return false;
    }
    if (s.view && (!s.view->mapped || !s.view->visible)) {
        s.Restore();
        return false;
    }
    if (s.popup && (!s.popup->tree || !s.popup->native || !s.popup->native->base ||
                    !s.popup->native->base->surface || !s.popup->native->base->surface->mapped)) {
        s.Restore();
        return false;
    }

    if (s.view || s.popup) {
        s.window_bounds = s.TargetWindowBounds();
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

WlrXdgPopup *SurfaceProjection::Popup() const noexcept
{
    return impl_->popup;
}

SurfaceProjectionPose SurfaceProjection::SubmittedPose() const noexcept
{
    return impl_->submitted;
}

bool SurfaceProjection::OwnsNode(const wlr_scene_node *node) const noexcept
{
    return impl_->proxy &&
           (node == &impl_->proxy->node ||
            (impl_->view && impl_->view->scene_tree && node == &impl_->view->scene_tree->node) ||
            (impl_->popup && impl_->popup->tree && node == &impl_->popup->tree->node));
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
