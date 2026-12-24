#include "wlr_surface_projection_p.hpp"

namespace prism::wm {

SurfaceProjection::Impl::Node::Node(Impl *owner, wlr_scene_node *node, Kind kind)
    : owner(owner), node(node), enabled(node->enabled), kind(kind)
{
    if (kind == Kind::Transparent) {
        opacity = wlr_scene_buffer_from_node(node)->opacity;
    }
    destroy.node = this;
    destroy.listener.notify = Gone;
    wl_signal_add(&node->events.destroy, &destroy.listener);
}

SurfaceProjection::Impl::Node::~Node()
{
    wl_list_remove(&destroy.listener.link);
}

void SurfaceProjection::Impl::Node::Gone(wl_listener *listener, void *)
{
    auto *entry = reinterpret_cast<Listener *>(listener)->node;
    entry->owner->content_dirty = true;
    if (entry->owner->view && entry->owner->view->scene_tree &&
        entry->node == &entry->owner->view->scene_tree->node) {
        entry->owner->view = nullptr;
        entry->owner->frozen = true;
        entry->owner->surfaces.clear();
    }
    if (entry->owner->popup && entry->owner->popup->tree &&
        entry->node == &entry->owner->popup->tree->node) {
        entry->owner->popup = nullptr;
        entry->owner->frozen = true;
        entry->owner->surfaces.clear();
    }
    entry->node = nullptr;
    wl_list_remove(&listener->link);
    wl_list_init(&listener->link);
}

SurfaceProjection::Impl::Surface::Surface(Impl *owner, wlr_surface *surface)
    : owner(owner), surface(surface)
{
    commit.surface = destroy.surface = this;
    commit.listener.notify = Commit;
    destroy.listener.notify = Gone;
    wl_signal_add(&surface->events.commit, &commit.listener);
    wl_signal_add(&surface->events.destroy, &destroy.listener);
}

SurfaceProjection::Impl::Surface::~Surface()
{
    wl_list_remove(&commit.listener.link);
    wl_list_remove(&destroy.listener.link);
}

void SurfaceProjection::Impl::Surface::Commit(wl_listener *listener, void *)
{
    auto *entry = reinterpret_cast<Listener *>(listener)->surface;
    ++entry->owner->counters.source_commits;
    constexpr auto content_fields = WLR_SURFACE_STATE_BUFFER | WLR_SURFACE_STATE_SURFACE_DAMAGE |
                                    WLR_SURFACE_STATE_BUFFER_DAMAGE | WLR_SURFACE_STATE_TRANSFORM |
                                    WLR_SURFACE_STATE_SCALE | WLR_SURFACE_STATE_VIEWPORT |
                                    WLR_SURFACE_STATE_OFFSET;
    entry->owner->content_dirty |= (entry->surface->current.committed & content_fields) != 0;
    for (const auto &saved : entry->owner->hidden) {
        if (!saved->node || saved->kind != Node::Kind::Transparent) {
            continue;
        }
        auto *buffer = wlr_scene_buffer_from_node(saved->node);
        const auto *scene_surface = wlr_scene_surface_try_from_buffer(buffer);
        if (scene_surface && scene_surface->surface == entry->surface) {
            // The native scene commit listener ran first and installed current alpha.
            saved->opacity = buffer->opacity;
        }
    }
    // Includes callback-only commits while native leaves are transparent.
    entry->owner->Wake();
}

void SurfaceProjection::Impl::Surface::Gone(wl_listener *listener, void *)
{
    auto *entry = reinterpret_cast<Listener *>(listener)->surface;
    entry->owner->content_dirty = true;
    entry->surface = nullptr;
    wl_list_remove(&entry->commit.listener.link);
    wl_list_init(&entry->commit.listener.link);
    wl_list_remove(&listener->link);
    wl_list_init(&listener->link);
    entry->owner->Wake();
}

void SurfaceProjection::Impl::Wake()
{
    dirty = true;
    if (proxy && proxy->buffer) {
        wlr_scene_buffer_set_buffer_with_damage(proxy, proxy->buffer, nullptr);
    }
    for (auto *output : outputs) {
        wlr_output_schedule_frame(output->output);
    }
}

void SurfaceProjection::Impl::Detach()
{
    surfaces.clear();
    hidden.clear();
}

void SurfaceProjection::Impl::Enter(wl_listener *listener, void *data)
{
    auto &s = *reinterpret_cast<Listener *>(listener)->owner;
    auto *output = static_cast<wlr_scene_output *>(data);
    if (std::find(s.outputs.begin(), s.outputs.end(), output) == s.outputs.end()) {
        s.outputs.push_back(output);
    }
}

void SurfaceProjection::Impl::Leave(wl_listener *listener, void *data)
{
    auto &s = *reinterpret_cast<Listener *>(listener)->owner;
    auto *output = static_cast<wlr_scene_output *>(data);
    std::erase(s.outputs, output);
}

void SurfaceProjection::Impl::Sample(wl_listener *listener, void *data)
{
    auto &s = *reinterpret_cast<Listener *>(listener)->owner;
    const auto *event = static_cast<wlr_scene_output_sample_event *>(data);
    if (!s.proxy || event->output != s.proxy->primary_output) {
        return;
    }
    s.sampled = true;
    for (const auto &entry : s.surfaces) {
        if (entry->surface) {
            wlr_presentation_surface_textured_on_output(entry->surface, event->output->output);
            ++s.counters.presentation_samples;
        }
    }
}

void SurfaceProjection::Impl::Frame(wl_listener *listener, void *data)
{
    auto &s = *reinterpret_cast<Listener *>(listener)->owner;
    const auto *now = static_cast<timespec *>(data);
    for (const auto &entry : s.surfaces) {
        if (entry->surface) {
            wlr_surface_send_frame_done(entry->surface, now);
            ++s.counters.frame_callbacks;
        }
    }
}

void SurfaceProjection::Impl::ProxyGone(wl_listener *listener, void *)
{
    auto &s = *reinterpret_cast<Listener *>(listener)->owner;
    s.proxy = nullptr;
    s.outputs.clear();
    wl_list_remove(&s.output_enter.listener.link);
    wl_list_init(&s.output_enter.listener.link);
    wl_list_remove(&s.output_leave.listener.link);
    wl_list_init(&s.output_leave.listener.link);
    wl_list_remove(&s.output_sample.listener.link);
    wl_list_init(&s.output_sample.listener.link);
    wl_list_remove(&s.frame_done.listener.link);
    wl_list_init(&s.frame_done.listener.link);
    wl_list_remove(&listener->link);
    wl_list_init(&listener->link);
}

} // namespace prism::wm
