#include "wlr_server_internal.hpp"

#include <cmath>

namespace prism::wm {

WlrXdgView *WlrServer::FindViewByNodeId(std::uint64_t node_id) const
{
    if (!compositor_ || node_id == 0U) {
        return nullptr;
    }

    const auto &engine = compositor_->GetTreeEngine();
    const Window *win = engine.FindWindowByNodeId(node_id);
    if (!win) {
        if (const auto minimized = engine.FindMinimizedWindow(node_id)) {
            win = minimized.get();
        }
    }
    if (!win) {
        return nullptr;
    }

    for (const auto &view : xdg_views_) {
        if (view && view->managed.get() == win && view->mapped) {
            return view.get();
        }
    }
    return nullptr;
}

void WlrServer::HandleXdgMinimize(WlrXdgView *view)
{
    MinimizeXdgView(view);
}

void WlrServer::MinimizeXdgView(WlrXdgView *view)
{
    if (!view || view->dialog || !view->mapped || !view->managed || !compositor_) {
        return;
    }
    if (view->minimized) {
        return;
    }

    if (view->fullscreen) {
        view->fullscreen = false;
        view->managed->SetFullscreen(false);
        wlr_xdg_toplevel_set_fullscreen(view->toplevel, false);
        fullscreen_bar_visible_ = false;
        fullscreen_node_id_ = 0U;
    }

    CloseXdgPopups(view);
    DropWorkspaceViewTransition(view);
    EraseSurfaceGeometry(view);
    EraseOverviewGeometry(view);
    DismissLayoutPopover();

    const std::uint64_t node_id = compositor_->GetTreeEngine().FindNodeIdForWindow(view->managed);
    if (node_id != 0U && surface_anchors_) {
        if (const auto anchor = surface_anchors_->ResolveGlobalAnchor(
                contracts::SurfaceAnchorTargetKind::WindowMinimize, node_id)) {
            PRISM_LOG_INFO("WLR-ANCHOR",
                           "Minimize target node=%llu global=(%.1f,%.1f %.1fx%.1f) r=%.1f",
                           static_cast<unsigned long long>(node_id), anchor->global_bounds.x,
                           anchor->global_bounds.y, anchor->global_bounds.width,
                           anchor->global_bounds.height, anchor->corner_radius);
        }
    }

    if (!compositor_->GetTreeEngine().MinimizeWindow(view->managed)) {
        return;
    }

    view->minimized = true;
    view->visible = false;
    view->managed->SetVisible(false);
    if (view->scene_tree) {
        wlr_scene_node_set_enabled(&view->scene_tree->node, false);
    }
    if (focused_xdg_view_ == view) {
        if (view->toplevel) {
            wlr_xdg_toplevel_set_activated(view->toplevel, false);
        }
        focused_xdg_view_ = nullptr;
    }

    ArrangeXdgViews();
    SynchronizeXdgFocus();
    InvalidateLayoutSnapshot();
    PublishLayoutSnapshot();
}

bool WlrServer::RestoreMinimizedNode(std::uint64_t node_id, std::uint32_t target_slot_id)
{
    if (!compositor_ || node_id == 0U) {
        return false;
    }

    auto restored = compositor_->GetTreeEngine().RestoreWindow(node_id, target_slot_id);
    if (!restored || !restored->GetWindow()) {
        return false;
    }

    WlrXdgView *target_view = nullptr;
    for (const auto &view : xdg_views_) {
        if (view && view->managed == restored->GetWindow() && view->mapped) {
            view->minimized = false;
            target_view = view.get();
            break;
        }
    }

    if (overview_active_) {
        SetOverview(false);
    }
    DismissLayoutPopover();
    ArrangeXdgViews();
    if (target_view) {
        FocusXdgView(target_view);
    } else {
        SynchronizeXdgFocus();
    }
    InvalidateLayoutSnapshot();
    PublishLayoutSnapshot();
    return true;
}

bool WlrServer::ApplyLayoutTemplateCommand(std::uint64_t node_id, std::string_view template_id,
                                           std::uint32_t slot_index)
{
    if (!compositor_ || template_id.empty()) {
        return false;
    }

    const auto *tmpl = layout_templates_.FindById(template_id);
    if (!tmpl || slot_index >= tmpl->slot_count) {
        return false;
    }

    DismissLayoutPopover();
    if (!compositor_->GetTreeEngine().ApplyLayoutTemplate(node_id, *tmpl, slot_index)) {
        return false;
    }

    ArrangeXdgViews();
    SynchronizeXdgFocus();
    InvalidateLayoutSnapshot();
    PublishLayoutSnapshot();
    return true;
}

void WlrServer::SetLayoutPopover(std::uint64_t node_id, contracts::LogicalRect anchor, bool open)
{
    contracts::LayoutPopoverTarget next{};
    if (open && node_id != 0U) {
        next.node_id = node_id;
        next.anchor_bounds = anchor;
        next.open = true;
    }
    if (layout_popover_ == next) {
        return;
    }
    layout_popover_ = next;
    InvalidateLayoutSnapshot();
    PublishLayoutSnapshot();
}

void WlrServer::DismissLayoutPopover()
{
    if (!layout_popover_.open && layout_popover_.node_id == 0U) {
        return;
    }
    layout_popover_ = {};
    InvalidateLayoutSnapshot();
    PublishLayoutSnapshot();
}

void WlrServer::CleanupViewWindowState(WlrXdgView *view)
{
    if (!view || !view->managed || !compositor_) {
        return;
    }
    const std::uint64_t nid = compositor_->GetTreeEngine().FindNodeIdForWindow(view->managed);
    if (nid != 0U) {
        if (layout_popover_.open && layout_popover_.node_id == nid) {
            layout_popover_ = {};
        }
        if (fullscreen_node_id_ == nid) {
            fullscreen_bar_visible_ = false;
            fullscreen_node_id_ = 0U;
        }
    }
}

void WlrServer::HandleWindowWorkspaceCommand(const contracts::WorkspaceCommand &cmd)
{
    if (!compositor_) {
        return;
    }

    switch (cmd.op) {
    case contracts::WorkspaceCommandOp::MinimizeNode:
        if (auto *view = FindViewByNodeId(cmd.node_id)) {
            MinimizeXdgView(view);
        }
        return;
    case contracts::WorkspaceCommandOp::RestoreNode: {
        const std::uint32_t slot = cmd.delta > 0 ? static_cast<std::uint32_t>(cmd.delta) : 0U;
        (void)RestoreMinimizedNode(cmd.node_id, slot);
        return;
    }
    case contracts::WorkspaceCommandOp::ToggleFullscreenNode:
        if (auto *view = FindViewByNodeId(cmd.node_id)) {
            if (view->minimized) {
                (void)RestoreMinimizedNode(cmd.node_id, 0U);
            }
            DismissLayoutPopover();
            SetXdgFullscreen(view, !view->fullscreen);
            if (!view->fullscreen) {
                fullscreen_bar_visible_ = false;
                fullscreen_node_id_ = 0U;
            }
            InvalidateLayoutSnapshot();
            PublishLayoutSnapshot();
        }
        return;
    case contracts::WorkspaceCommandOp::CloseNode:
        if (auto *view = FindViewByNodeId(cmd.node_id)) {
            DismissLayoutPopover();
            if (view->toplevel) {
                wlr_xdg_toplevel_send_close(view->toplevel);
            }
        }
        return;
    case contracts::WorkspaceCommandOp::ApplyTemplateSlot:
        if (cmd.delta >= 0) {
            (void)ApplyLayoutTemplateCommand(cmd.node_id, cmd.preset_id,
                                             static_cast<std::uint32_t>(cmd.delta));
        }
        return;
    case contracts::WorkspaceCommandOp::FlipAxis:
        DismissLayoutPopover();
        if (compositor_->GetTreeEngine().FlipContainerAxis(cmd.node_id)) {
            ArrangeXdgViews();
            SynchronizeXdgFocus();
        }
        return;
    case contracts::WorkspaceCommandOp::EqualizeWorkspace:
        DismissLayoutPopover();
        if (compositor_->GetTreeEngine().EqualizeWorkspace()) {
            ArrangeXdgViews();
            SynchronizeXdgFocus();
        }
        return;
    case contracts::WorkspaceCommandOp::DismissPlaceholder:
        if (cmd.delta > 0 && compositor_->GetTreeEngine().ReleasePlaceholder(
                                 cmd.workspace_name, static_cast<std::uint32_t>(cmd.delta))) {
            ArrangeXdgViews();
            SynchronizeXdgFocus();
        }
        return;
    case contracts::WorkspaceCommandOp::DismissLayoutPopover:
        DismissLayoutPopover();
        return;
    default:
        return;
    }
}

namespace {

struct ToplevelDecorationBinding {
    WlrServer *server{nullptr};
    wlr_xdg_toplevel_decoration_v1 *decoration{nullptr};
    wl_listener request_mode{};
    wl_listener commit{};
    wl_listener destroy{};

    static void ApplyMode(ToplevelDecorationBinding *self)
    {
        if (!self || !self->decoration || !self->decoration->toplevel ||
            !self->decoration->toplevel->base || !self->decoration->toplevel->base->initialized) {
            return;
        }
        const bool is_dialog = self->decoration->toplevel->parent != nullptr;
        const auto mode = is_dialog ? WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE
                                    : WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE;
        wlr_xdg_toplevel_decoration_v1_set_mode(self->decoration, mode);
    }

    static void OnRequestMode(wl_listener *listener, void *)
    {
        auto *self = WlContainerOf<ToplevelDecorationBinding>(
            listener, offsetof(ToplevelDecorationBinding, request_mode));
        ApplyMode(self);
    }

    static void OnCommit(wl_listener *listener, void *)
    {
        auto *self = WlContainerOf<ToplevelDecorationBinding>(
            listener, offsetof(ToplevelDecorationBinding, commit));
        if (self->decoration && self->decoration->toplevel && self->decoration->toplevel->base &&
            self->decoration->toplevel->base->initial_commit) {
            ApplyMode(self);
            wl_list_remove(&self->commit.link);
            wl_list_init(&self->commit.link);
        }
    }

    static void OnDestroy(wl_listener *listener, void *)
    {
        auto *self = WlContainerOf<ToplevelDecorationBinding>(
            listener, offsetof(ToplevelDecorationBinding, destroy));
        wl_list_remove(&self->request_mode.link);
        wl_list_remove(&self->commit.link);
        wl_list_remove(&self->destroy.link);
        delete self;
    }
};

} // namespace

void WlrServer::HandleNewToplevelDecoration(wlr_xdg_toplevel_decoration_v1 *decoration)
{
    if (!decoration || !decoration->toplevel) {
        return;
    }

    auto *binding = new ToplevelDecorationBinding();
    binding->server = this;
    binding->decoration = decoration;
    binding->request_mode.notify = ToplevelDecorationBinding::OnRequestMode;
    binding->commit.notify = ToplevelDecorationBinding::OnCommit;
    binding->destroy.notify = ToplevelDecorationBinding::OnDestroy;
    wl_list_init(&binding->commit.link);
    wl_signal_add(&decoration->events.request_mode, &binding->request_mode);
    wl_signal_add(&decoration->events.destroy, &binding->destroy);

    if (decoration->toplevel->base && decoration->toplevel->base->initialized) {
        ToplevelDecorationBinding::ApplyMode(binding);
    } else if (decoration->toplevel->base && decoration->toplevel->base->surface) {
        wl_signal_add(&decoration->toplevel->base->surface->events.commit, &binding->commit);
    }
}

WlrXdgView *WlrServer::FindChromeDragTarget(const WlrXdgView *source, double gx, double gy) const
{
    for (const auto &view : xdg_views_) {
        if (!view || view.get() == source || !view->mapped || !view->visible || view->dialog ||
            view->fullscreen) {
            continue;
        }
        if (gx >= view->x && gx < view->x + view->width && gy >= view->y &&
            gy < view->y + view->height) {
            return view.get();
        }
    }
    return nullptr;
}

void WlrServer::CommitChromeDrag(WlrXdgView *source, WlrXdgView *target,
                                 tree::BlueprintDropZone zone)
{
    if (!source || !target || !source->managed || !target->managed || !compositor_) {
        return;
    }
    auto &engine = compositor_->GetTreeEngine();
    const std::uint64_t src_id = engine.FindNodeIdForWindow(source->managed);
    const std::uint64_t tgt_id = engine.FindNodeIdForWindow(target->managed);
    if (src_id == 0U || tgt_id == 0U || src_id == tgt_id) {
        return;
    }
    if (engine.MoveNodeRelative(src_id, tgt_id, zone)) {
        ArrangeXdgViews();
        SynchronizeXdgFocus();
        InvalidateLayoutSnapshot();
        PublishLayoutSnapshot();
    }
}

void WlrServer::UpdateFullscreenEdgeReveal(double, double gy)
{
    if (fullscreen_node_id_ == 0U) {
        if (fullscreen_bar_visible_) {
            fullscreen_bar_visible_ = false;
            InvalidateLayoutSnapshot();
            PublishLayoutSnapshot();
        }
        return;
    }

    const auto output = PrimaryLogicalBounds();
    const double rel_y = gy - static_cast<double>(output.y);
    if (!fullscreen_bar_visible_ && rel_y <= 2.0) {
        fullscreen_bar_visible_ = true;
        InvalidateLayoutSnapshot();
        PublishLayoutSnapshot();
    } else if (fullscreen_bar_visible_ && rel_y > 58.0) {
        fullscreen_bar_visible_ = false;
        InvalidateLayoutSnapshot();
        PublishLayoutSnapshot();
    }
}

void WlrServer::SyncAllWindowDecorations()
{
    if (!window_decorations_) {
        return;
    }
    for (auto &view : xdg_views_) {
        if (view) {
            window_decorations_->SyncView(view.get(), theme_snapshot_.get());
        }
    }
}

wlr_scene_tree *WlrServer::ChromeOverlayParentTree() const noexcept
{
    return overlay_tree_ ? overlay_tree_ : chrome_tree_;
}

} // namespace prism::wm
