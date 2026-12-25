#include "wlr_server_internal.hpp"

#include <algorithm>
#include <array>

namespace prism::wm {
namespace {

bool IsTopRecoveryLayer(const WlrLayerSurface &item) noexcept
{
    if (!item.layer_surface || item.current_layer != ZWLR_LAYER_SHELL_V1_LAYER_TOP) {
        return false;
    }
    const auto anchor = item.layer_surface->current.anchor;
    return (anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP) != 0U &&
           (anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM) == 0U;
}

bool SameBox(const wlr_box &a, int x, int y, int w, int h) noexcept
{
    return a.x == x && a.y == y && a.width == w && a.height == h;
}

void ApplyExclusiveZone(const wlr_layer_surface_v1 &ls, wlr_box &usable_target) noexcept
{
    const auto anchor = ls.current.anchor;
    const int ez = ls.current.exclusive_zone;
    constexpr std::uint32_t kHoriz =
        ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
    constexpr std::uint32_t kVert =
        ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;
    if ((anchor & kVert) == ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP) {
        const int d = ez + ls.current.margin.top;
        usable_target.y += d;
        usable_target.height = std::max(1, usable_target.height - d);
    } else if ((anchor & kVert) == ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM) {
        const int d = ez + ls.current.margin.bottom;
        usable_target.height = std::max(1, usable_target.height - d);
    } else if ((anchor & kHoriz) == ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT) {
        const int d = ez + ls.current.margin.left;
        usable_target.x += d;
        usable_target.width = std::max(1, usable_target.width - d);
    } else if ((anchor & kHoriz) == ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT) {
        const int d = ez + ls.current.margin.right;
        usable_target.width = std::max(1, usable_target.width - d);
    }
}

wlr_box ComputeLayerTargetBox(const wlr_layer_surface_v1 &ls, const wlr_box &full_area,
                              const wlr_box &usable_target) noexcept
{
    const wlr_box bounds = ls.current.exclusive_zone < 0 ? full_area : usable_target;
    const auto anchor = ls.current.anchor;
    constexpr std::uint32_t kHoriz =
        ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
    constexpr std::uint32_t kVert =
        ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;

    int w = static_cast<int>(ls.current.desired_width);
    int h = static_cast<int>(ls.current.desired_height);
    int x = bounds.x;
    int y = bounds.y;

    if ((anchor & kHoriz) == kHoriz && w == 0) {
        x = bounds.x + static_cast<int>(ls.current.margin.left);
        w = bounds.width - static_cast<int>(ls.current.margin.left) -
            static_cast<int>(ls.current.margin.right);
    } else if ((anchor & kHoriz) == ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT) {
        x = bounds.x + static_cast<int>(ls.current.margin.left);
    } else if ((anchor & kHoriz) == ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT) {
        x = bounds.x + bounds.width - w - static_cast<int>(ls.current.margin.right);
    } else {
        x = bounds.x + (bounds.width - w) / 2;
    }

    if ((anchor & kVert) == kVert && h == 0) {
        y = bounds.y + static_cast<int>(ls.current.margin.top);
        h = bounds.height - static_cast<int>(ls.current.margin.top) -
            static_cast<int>(ls.current.margin.bottom);
    } else if ((anchor & kVert) == ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP) {
        y = bounds.y + static_cast<int>(ls.current.margin.top);
    } else if ((anchor & kVert) == ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM) {
        y = bounds.y + bounds.height - h - static_cast<int>(ls.current.margin.bottom);
    } else {
        y = bounds.y + (bounds.height - h) / 2;
    }

    return {x, y, std::max(0, w), std::max(0, h)};
}

bool ConfigureLayerSurface(WlrLayerSurface &item, const wlr_box &full_area,
                           wlr_box &usable_target) noexcept
{
    auto *ls = item.layer_surface;
    if (!ls || !ls->initialized || !item.scene_layer) {
        return false;
    }
    const wlr_box target_box = ComputeLayerTargetBox(*ls, full_area, usable_target);
    const bool same_geometry = ls->configured && !item.needs_configure &&
                               item.scene_layer->tree->node.x == target_box.x &&
                               item.scene_layer->tree->node.y == target_box.y &&
                               static_cast<int>(ls->current.actual_width) == target_box.width &&
                               static_cast<int>(ls->current.actual_height) == target_box.height;
    const bool same_areas = ls->configured && !item.needs_configure &&
                            SameBox(full_area, item.last_full_x, item.last_full_y, item.last_full_w,
                                    item.last_full_h) &&
                            SameBox(usable_target, item.last_usable_x, item.last_usable_y,
                                    item.last_usable_w, item.last_usable_h);
    if (!same_areas && !same_geometry) {
        item.last_full_x = full_area.x;
        item.last_full_y = full_area.y;
        item.last_full_w = full_area.width;
        item.last_full_h = full_area.height;
        item.last_usable_x = usable_target.x;
        item.last_usable_y = usable_target.y;
        item.last_usable_w = usable_target.width;
        item.last_usable_h = usable_target.height;
        wlr_scene_layer_surface_v1_configure(item.scene_layer, &full_area, &usable_target);
        item.needs_configure = false;
    } else {
        item.last_full_x = full_area.x;
        item.last_full_y = full_area.y;
        item.last_full_w = full_area.width;
        item.last_full_h = full_area.height;
        item.last_usable_x = usable_target.x;
        item.last_usable_y = usable_target.y;
        item.last_usable_w = usable_target.width;
        item.last_usable_h = usable_target.height;
        if (ls->current.exclusive_zone > 0) {
            // Re-apply exclusive zone reduction to usable_target without resending configure.
            ApplyExclusiveZone(*ls, usable_target);
        }
    }

    const int nx = item.scene_layer->tree->node.x;
    const int ny = item.scene_layer->tree->node.y;
    const int nw = static_cast<int>(ls->current.actual_width);
    const int nh = static_cast<int>(ls->current.actual_height);
    if (item.x == nx && item.y == ny && item.width == nw && item.height == nh) {
        return false;
    }
    item.x = nx;
    item.y = ny;
    item.width = nw;
    item.height = nh;
    return true;
}

} // namespace

WlrLayerSurface::WlrLayerSurface()
{
    for (auto *listener : {&map, &unmap, &commit, &destroy, &new_popup}) {
        wl_list_init(&listener->link);
    }
}

WlrLayerSurface::~WlrLayerSurface()
{
    for (auto *listener : {&map, &unmap, &commit, &destroy, &new_popup}) {
        wl_list_remove(&listener->link);
    }
}

void handle_server_new_layer_surface(wl_listener *listener, void *data)
{
    auto *sig =
        WlContainerOf<WlrServerSignals>(listener, offsetof(WlrServerSignals, new_layer_surface));
    sig->server->HandleNewLayerSurface(static_cast<wlr_layer_surface_v1 *>(data));
}

void WlrLayerSurface::Map(wl_listener *listener, void *)
{
    auto *item = WlContainerOf<WlrLayerSurface>(listener, offsetof(WlrLayerSurface, map));
    item->server->HandleLayerMap(item);
}

void WlrLayerSurface::Unmap(wl_listener *listener, void *)
{
    auto *item = WlContainerOf<WlrLayerSurface>(listener, offsetof(WlrLayerSurface, unmap));
    item->server->HandleLayerUnmap(item);
}

void WlrLayerSurface::Commit(wl_listener *listener, void *)
{
    auto *item = WlContainerOf<WlrLayerSurface>(listener, offsetof(WlrLayerSurface, commit));
    item->server->HandleLayerCommit(item);
}

void WlrLayerSurface::Destroy(wl_listener *listener, void *)
{
    auto *item = WlContainerOf<WlrLayerSurface>(listener, offsetof(WlrLayerSurface, destroy));
    item->server->HandleLayerDestroy(item);
}

void WlrLayerSurface::NewPopup(wl_listener *listener, void *data)
{
    auto *item = WlContainerOf<WlrLayerSurface>(listener, offsetof(WlrLayerSurface, new_popup));
    item->server->HandleLayerNewPopup(item, static_cast<wlr_xdg_popup *>(data));
}

wlr_scene_tree *WlrServer::LayerTreeFor(std::uint32_t layer) const noexcept
{
    switch (layer) {
    case ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND:
        return background_tree_;
    case ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM:
        return bottom_tree_ ? bottom_tree_ : background_tree_;
    case ZWLR_LAYER_SHELL_V1_LAYER_TOP:
        return chrome_tree_;
    case ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY:
        return overlay_tree_ ? overlay_tree_ : chrome_tree_;
    default:
        return chrome_tree_;
    }
}

bool WlrServer::HasLayerSurfacePrivilege(const wl_client *client) const noexcept
{
    if (!client) {
        return false;
    }
    pid_t peer = -1;
    uid_t uid = static_cast<uid_t>(-1);
    wl_client_get_credentials(const_cast<wl_client *>(client), &peer, &uid, nullptr);
    if (uid != geteuid()) {
        return false;
    }
    const auto found = registrations_.find(peer);
    if (found == registrations_.end()) {
        return false;
    }
    return found->second->permit.HasWmCapability(contracts::WmCapabilityFlags::LayerSurface);
}

WlrLayerSurface *WlrServer::FindLayerSurface(wlr_surface *surface) const noexcept
{
    if (!surface) {
        return nullptr;
    }
    auto *root = wlr_surface_get_root_surface(surface);
    for (const auto &item : layer_surfaces_) {
        if (item && item->layer_surface && item->layer_surface->surface == root) {
            return item.get();
        }
    }
    return nullptr;
}

void WlrServer::NotifyLayerSurface(WlrLayerSurface *item, launch::ControlType type)
{
    if (!control_ || !item || !item->instance) {
        return;
    }
    launch::ControlMessage message;
    message.type = type;
    message.permit.session = control_session_;
    message.permit.instance = {item->instance};
    message.permit.pid = static_cast<std::uint32_t>(item->pid);
    if (const auto found = registrations_.find(item->pid);
        found != registrations_.end() && found->second->permit.instance.value == item->instance) {
        message.permit.wm_capabilities = found->second->permit.wm_capabilities;
    }
    message.success = true;
    if (!control_->Queue(launch::EncodeControl(message))) {
        control_failed_ = true;
    }
}

void WlrServer::HandleNewLayerSurface(wlr_layer_surface_v1 *layer_surface)
{
    if (!layer_surface || !layer_surface->surface) {
        return;
    }
    auto *client = wl_resource_get_client(layer_surface->resource);
    if (!HasLayerSurfacePrivilege(client)) {
        wl_client_post_implementation_error(client, "Client lacks wm.layer_surface capability");
        return;
    }

    if (!layer_surface->output) {
        auto enabled = std::find_if(outputs_.begin(), outputs_.end(), [](const auto &out) {
            return out && out->wlr_output && out->wlr_output->enabled;
        });
        if (enabled == outputs_.end()) {
            wlr_layer_surface_v1_destroy(layer_surface);
            return;
        }
        layer_surface->output = (*enabled)->wlr_output;
    }

    pid_t peer = -1;
    uid_t uid{};
    wl_client_get_credentials(client, &peer, &uid, nullptr);
    std::uint64_t instance{};
    if (auto found = registrations_.find(peer); found != registrations_.end()) {
        auto &r = *found->second;
        pollfd dead{r.pidfd, POLLIN, 0};
        if (uid != geteuid() || poll(&dead, 1, 0) != 0 ||
            (!r.consumed && r.permit.expires_ns <= launch::MonotonicNs())) {
            wl_client_post_implementation_error(client,
                                                "Prism launch registration expired or invalid");
            return;
        }
        r.consumed = true;
        instance = r.permit.instance.value;
    }

    auto *parent = LayerTreeFor(layer_surface->pending.layer);
    auto *scene_layer = wlr_scene_layer_surface_v1_create(parent, layer_surface);
    if (!scene_layer) {
        wlr_layer_surface_v1_destroy(layer_surface);
        return;
    }

    auto record = std::make_unique<WlrLayerSurface>();
    record->server = this;
    record->layer_surface = layer_surface;
    record->scene_layer = scene_layer;
    record->current_layer = layer_surface->pending.layer;
    record->pid = peer;
    record->instance = instance;
    record->needs_configure = true;
    layer_surface->data = record.get();

    record->map.notify = WlrLayerSurface::Map;
    record->unmap.notify = WlrLayerSurface::Unmap;
    record->commit.notify = WlrLayerSurface::Commit;
    record->destroy.notify = WlrLayerSurface::Destroy;
    record->new_popup.notify = WlrLayerSurface::NewPopup;
    wl_signal_add(&layer_surface->surface->events.map, &record->map);
    wl_signal_add(&layer_surface->surface->events.unmap, &record->unmap);
    wl_signal_add(&layer_surface->surface->events.commit, &record->commit);
    wl_signal_add(&layer_surface->events.destroy, &record->destroy);
    wl_signal_add(&layer_surface->events.new_popup, &record->new_popup);

    PRISM_LOG_INFO("WLR-LAYER", "New layer surface namespace='%s' layer=%u pid=%d",
                   layer_surface->layer_namespace ? layer_surface->layer_namespace : "",
                   static_cast<unsigned>(layer_surface->pending.layer), peer);
    layer_surfaces_.push_back(std::move(record));
}

void WlrServer::HandleLayerCommit(WlrLayerSurface *item)
{
    if (!item || !item->layer_surface || !item->scene_layer) {
        return;
    }
    const auto committed = item->layer_surface->current.committed;
    if (item->layer_surface->initial_commit || committed != 0U) {
        if (item->layer_surface->current.layer != item->current_layer) {
            item->current_layer = item->layer_surface->current.layer;
            if (auto *target = LayerTreeFor(item->current_layer)) {
                wlr_scene_node_reparent(&item->scene_layer->tree->node, target);
            }
        }
        item->needs_configure = true;
        ArrangeXdgViews();
    }
}

void WlrServer::HandleLayerMap(WlrLayerSurface *item)
{
    if (!item || !item->layer_surface) {
        return;
    }
    item->mapped = true;
    item->needs_configure = true;
    NotifyLayerSurface(item, launch::ControlType::Mapped);
    ArrangeXdgViews();
    SynchronizeXdgFocus();
    PRISM_LOG_INFO("WLR-LAYER", "Mapped layer surface namespace='%s' layer=%u pid=%d (%dx%d)",
                   item->layer_surface->layer_namespace ? item->layer_surface->layer_namespace : "",
                   static_cast<unsigned>(item->current_layer), item->pid, item->width,
                   item->height);
}

void WlrServer::HandleLayerUnmap(WlrLayerSurface *item)
{
    if (!item || !item->layer_surface) {
        return;
    }
    CloseXdgPopupsForSurface(item->layer_surface->surface);
    auto *surf = item->layer_surface->surface;
    std::erase_if(popup_exits_,
                  [surf](const PopupExit &exit) { return exit.owner_surface == surf; });
    layout_controls_.Revoke({item->instance});
    const bool recovery_control =
        IsTopRecoveryLayer(*item) ||
        (registrations_.contains(item->pid) && registrations_.at(item->pid)->permit.HasWmCapability(
                                                   contracts::WmCapabilityFlags::LayoutControl));
    item->mapped = false;
    item->visible = false;
    NotifyLayerSurface(item, launch::ControlType::Unmapped);
    if (seat_ && seat_->keyboard_state.focused_surface == item->layer_surface->surface) {
        wlr_seat_keyboard_notify_clear_focus(seat_);
    }
    if (seat_ && seat_->pointer_state.focused_surface == item->layer_surface->surface) {
        wlr_seat_pointer_notify_clear_focus(seat_);
    }
    if (recovery_control) {
        RestoreDesktopGroup(true);
    }
    ArrangeXdgViews();
    SynchronizeXdgFocus();
}

void WlrServer::HandleLayerDestroy(WlrLayerSurface *item)
{
    if (!item) {
        return;
    }
    if (item->layer_surface && item->layer_surface->surface) {
        auto *surf = item->layer_surface->surface;
        CloseXdgPopupsForSurface(surf);
        std::erase_if(popup_exits_,
                      [surf](const PopupExit &exit) { return exit.owner_surface == surf; });
    }
    layout_controls_.Revoke({item->instance});
    const bool recovery_control =
        IsTopRecoveryLayer(*item) ||
        (registrations_.contains(item->pid) && registrations_.at(item->pid)->permit.HasWmCapability(
                                                   contracts::WmCapabilityFlags::LayoutControl));
    auto it = std::find_if(layer_surfaces_.begin(), layer_surfaces_.end(),
                           [item](const auto &candidate) { return candidate.get() == item; });
    if (it != layer_surfaces_.end()) {
        layer_surfaces_.erase(it);
    }
    if (recovery_control) {
        RestoreDesktopGroup(true);
    }
    ArrangeXdgViews();
    SynchronizeXdgFocus();
}

core::Rect WlrServer::ArrangeLayerSurfaces(const core::Rect &output, bool fullscreen,
                                           bool immersive)
{
    const wlr_box full_area{static_cast<int>(std::round(output.x)),
                            static_cast<int>(std::round(output.y)),
                            std::max(1, static_cast<int>(std::round(output.width))),
                            std::max(1, static_cast<int>(std::round(output.height)))};
    wlr_box usable_area = full_area;

    constexpr std::array<std::uint32_t, 4> kOrder = {
        ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
        ZWLR_LAYER_SHELL_V1_LAYER_TOP,
        ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM,
        ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND,
    };

    // Pass 1: mapped exclusive-zone surfaces shrink usable_area first.
    for (const auto plane : kOrder) {
        for (auto &item : layer_surfaces_) {
            if (item && item->layer_surface && item->mapped && item->current_layer == plane &&
                item->layer_surface->current.exclusive_zone > 0) {
                if (ConfigureLayerSurface(*item, full_area, usable_area)) {
                    CloseXdgPopupsForSurface(item->layer_surface->surface);
                }
            }
        }
    }

    // Pass 2: non-exclusive mapped surfaces and newly initialized (unmapped) surfaces.
    for (const auto plane : kOrder) {
        for (auto &item : layer_surfaces_) {
            if (!item || !item->layer_surface || item->current_layer != plane) {
                continue;
            }
            if (item->mapped && item->layer_surface->current.exclusive_zone > 0) {
                continue;
            }
            wlr_box temp = usable_area;
            if (ConfigureLayerSurface(*item, full_area, temp)) {
                CloseXdgPopupsForSurface(item->layer_surface->surface);
            }
        }
    }

    // Visibility & recovery clip driven strictly by standard layer plane semantics.
    for (auto &item : layer_surfaces_) {
        if (!item || !item->layer_surface || !item->scene_layer) {
            continue;
        }
        const bool is_top_plane = item->current_layer == ZWLR_LAYER_SHELL_V1_LAYER_TOP;
        const bool is_recovery = IsTopRecoveryLayer(*item);
        const bool hidden =
            is_top_plane && (fullscreen || immersive) && !(recovery_visible_ && is_recovery);
        item->visible = item->mapped && !hidden;
        wlr_scene_node_set_enabled(&item->scene_layer->tree->node, item->visible);
        if (!item->visible) {
            CloseXdgPopupsForSurface(item->layer_surface->surface);
            CancelLayoutControlsForSurface(item->layer_surface->surface);
            CancelTouchesForSurface(item->layer_surface->surface);
        }
        if (is_recovery) {
            wlr_box clip{0, 0, std::max(1, item->width), std::max(1, item->height)};
            wlr_scene_subsurface_tree_set_clip(&item->scene_layer->tree->node,
                                               recovery_visible_ ? &clip : nullptr);
        }
    }

    work_area_ = {float(usable_area.x - full_area.x), float(usable_area.y - full_area.y),
                  float(std::max(1, usable_area.width)), float(std::max(1, usable_area.height))};
    return work_area_;
}

core::Rect WlrServer::WorkArea(int width, int height) const
{
    if (work_area_.width > 0.0f && work_area_.height > 0.0f) {
        return work_area_;
    }
    return {0.0f, 0.0f, float(std::max(1, width)), float(std::max(1, height))};
}

WlrLayerSurface *WlrServer::RecoveryLayerSurface() const
{
    for (const auto &item : layer_surfaces_) {
        if (!item || !item->mapped || !IsTopRecoveryLayer(*item)) {
            continue;
        }
        const auto registration = registrations_.find(item->pid);
        if (registration != registrations_.end() &&
            registration->second->permit.instance.value == item->instance &&
            LayoutPrincipal(registration->second->permit).mapped) {
            return item.get();
        }
    }
    return nullptr;
}

WlrLayerSurface *WlrServer::ExclusiveKeyboardLayer() const noexcept
{
    constexpr std::array<std::uint32_t, 4> kOrder = {
        ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
        ZWLR_LAYER_SHELL_V1_LAYER_TOP,
        ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM,
        ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND,
    };
    for (const auto plane : kOrder) {
        for (const auto &item : layer_surfaces_) {
            if (item && item->mapped && item->visible && item->current_layer == plane &&
                item->layer_surface &&
                item->layer_surface->current.keyboard_interactive ==
                    ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE) {
                return item.get();
            }
        }
    }
    return nullptr;
}

std::vector<SurfaceEffects::Target> WlrServer::LayerEffectTargets() const
{
    std::vector<SurfaceEffects::Target> targets;
    targets.reserve(layer_surfaces_.size());
    for (const auto &item : layer_surfaces_) {
        if (!item || !item->mapped || !item->visible || !item->layer_surface ||
            !item->layer_surface->surface || !item->scene_layer || !item->scene_layer->tree) {
            continue;
        }
        targets.push_back({item->layer_surface->surface, item->scene_layer->tree});
    }
    return targets;
}

} // namespace prism::wm
