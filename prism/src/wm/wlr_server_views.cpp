#include "wlr_server_internal.hpp"

namespace prism::wm {
namespace {
bool VisibleInLayout(std::shared_ptr<tree::TreeNode> node)
{
    while (node) {
        const auto parent = node->GetParent();
        const auto container = std::dynamic_pointer_cast<tree::ContainerNode>(parent);
        if (container &&
            (container->GetLayoutMode() == tree::LayoutMode::Tabbed ||
             container->GetLayoutMode() == tree::LayoutMode::Stacked) &&
            container->GetActiveChild() != node) {
            return false;
        }
        node = parent;
    }
    return true;
}
} // namespace

wlr_scene_tree *WlrServer::LayerTreeFor(contracts::SurfaceLayer layer) const noexcept
{
    switch (layer) {
    case contracts::SurfaceLayer::Background:
        return background_tree_;
    case contracts::SurfaceLayer::Normal:
        return windows_tree_;
    case contracts::SurfaceLayer::Chrome:
        return chrome_tree_;
    case contracts::SurfaceLayer::Overlay:
        return overlay_tree_ ? overlay_tree_ : chrome_tree_;
    }
    return windows_tree_;
}

core::Rect WlrServer::WorkArea(int width, int height) const
{
    const int safe_w = std::max(1, width);
    const int safe_h = std::max(1, height);
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
    std::array<std::uint64_t, 16> seen_slots{};
    std::size_t seen_count = 0;

    for (const auto &view : xdg_views_) {
        if (!view || !view->mapped || !view->IsShell()) {
            continue;
        }
        const auto &spec = view->shell_spec;
        if (spec.exclusive_edge == contracts::ShellExclusiveEdge::None ||
            spec.exclusive_thickness == 0U) {
            continue;
        }
        if (spec.slot_key != 0U) {
            bool duplicate = false;
            for (std::size_t i = 0; i < seen_count; ++i) {
                if (seen_slots[i] == spec.slot_key) {
                    duplicate = true;
                    break;
                }
            }
            if (duplicate) {
                continue;
            }
            if (seen_count < seen_slots.size()) {
                seen_slots[seen_count++] = spec.slot_key;
            }
        }
        const int thick = static_cast<int>(spec.exclusive_thickness);
        switch (spec.exclusive_edge) {
        case contracts::ShellExclusiveEdge::Top:
            top += thick;
            break;
        case contracts::ShellExclusiveEdge::Bottom:
            bottom += thick;
            break;
        case contracts::ShellExclusiveEdge::Left:
            left += thick;
            break;
        case contracts::ShellExclusiveEdge::Right:
            right += thick;
            break;
        case contracts::ShellExclusiveEdge::None:
            break;
        }
    }

    const int x = std::clamp(left, 0, safe_w - 1);
    const int y = std::clamp(top, 0, safe_h - 1);
    const int usable_w = std::max(1, safe_w - left - right);
    const int usable_h = std::max(1, safe_h - top - bottom);
    return {float(x), float(y), float(usable_w), float(usable_h)};
}

static void handle_xdg_set_app_id(wl_listener *listener, void *)
{
    auto *item = WlContainerOf<WlrXdgView>(listener, offsetof(WlrXdgView, set_app_id));
    if (item->managed) {
        item->managed->UpdateIdentity(item->toplevel->app_id ? item->toplevel->app_id : "",
                                      item->toplevel->title ? item->toplevel->title : "", item->pid,
                                      item->instance);
    }
}

static void handle_xdg_set_title(wl_listener *listener, void *)
{
    auto *item = WlContainerOf<WlrXdgView>(listener, offsetof(WlrXdgView, set_title));
    if (item->managed) {
        item->managed->UpdateIdentity(item->toplevel->app_id ? item->toplevel->app_id : "",
                                      item->toplevel->title ? item->toplevel->title : "", item->pid,
                                      item->instance);
    }
}

static void handle_xdg_commit(wl_listener *listener, void *)
{
    auto *item = WlContainerOf<WlrXdgView>(listener, offsetof(WlrXdgView, commit));
    item->server->HandleXdgCommit(item);
}

static void handle_xdg_set_parent(wl_listener *listener, void *)
{
    auto *view = WlContainerOf<WlrXdgView>(listener, offsetof(WlrXdgView, set_parent));
    view->server->HandleXdgParentChanged(view);
}

void WlrServer::HandleNewXdgToplevel(struct wlr_xdg_toplevel *toplevel)
{
    if (!toplevel || !windows_tree_) {
        return;
    }
    auto *client = wl_resource_get_client(toplevel->base->surface->resource);
    pid_t peer = -1;
    uid_t uid{};
    wl_client_get_credentials(client, &peer, &uid, nullptr);
    std::uint64_t instance{};
    contracts::ShellSurfaceSpec shell_spec{};
    if (auto found = registrations_.find(peer);
        found != registrations_.end() && !found->second->consumed) {
        auto &r = *found->second;
        pollfd dead{r.pidfd, POLLIN, 0};
        if (uid != geteuid() || poll(&dead, 1, 0) != 0 ||
            r.permit.expires_ns <= launch::MonotonicNs() ||
            (r.permit.IsShell() && !contracts::ValidShellSurfaceSpec(r.permit.shell)) ||
            (r.guard && !r.guard->Consume(r.permit, launch::MonotonicNs()))) {
            // A registered launch must fail if its identity expires; silently
            // mapping it as an ordinary window would conceal a Shell failure.
            wl_client_post_implementation_error(client,
                                                "Prism launch registration expired or invalid");
            return;
        }
        r.consumed = true;
        instance = r.permit.instance.value;
        shell_spec = r.permit.shell;
    }
    auto view = std::make_unique<WlrXdgView>();
    view->server = this;
    view->toplevel = toplevel;
    view->instance = instance;
    view->authorized_instance = instance;
    view->pid = peer;
    view->shell_spec = shell_spec;
    view->x = 0;
    view->y = 0;
    if (view->IsShell()) {
        const auto output = PrimaryLogicalBounds();
        auto bounds =
            ComputeShellSurfaceRect(view->shell_spec, int(output.width), int(output.height));
        bounds.x += output.x;
        bounds.y += output.y;
        view->x = static_cast<int>(bounds.x);
        view->y = static_cast<int>(bounds.y);
        view->width = static_cast<int>(bounds.width);
        view->height = static_cast<int>(bounds.height);
    }
    auto *parent = LayerTreeFor(view->shell_spec.layer);
    view->scene_tree = wlr_scene_xdg_surface_create(parent, toplevel->base);
    if (!view->scene_tree) {
        return;
    }
    wlr_scene_node_set_position(&view->scene_tree->node, view->x, view->y);
    wlr_scene_node_set_enabled(&view->scene_tree->node, false);
    view->map.notify = handle_xdg_map;
    view->unmap.notify = handle_xdg_unmap;
    view->destroy.notify = handle_xdg_destroy;
    view->request_maximize.notify = handle_xdg_maximize;
    view->request_fullscreen.notify = handle_xdg_fullscreen;
    wl_signal_add(&toplevel->base->surface->events.map, &view->map);
    wl_signal_add(&toplevel->base->surface->events.unmap, &view->unmap);
    wl_signal_add(&toplevel->events.destroy, &view->destroy);
    wl_signal_add(&toplevel->events.request_maximize, &view->request_maximize);
    wl_signal_add(&toplevel->events.request_fullscreen, &view->request_fullscreen);
    view->commit.notify = handle_xdg_commit;
    wl_signal_add(&toplevel->base->surface->events.commit, &view->commit);
    view->set_title.notify = handle_xdg_set_title;
    view->set_app_id.notify = handle_xdg_set_app_id;
    wl_signal_add(&toplevel->events.set_title, &view->set_title);
    wl_signal_add(&toplevel->events.set_app_id, &view->set_app_id);
    view->set_parent.notify = handle_xdg_set_parent;
    wl_signal_add(&toplevel->events.set_parent, &view->set_parent);
    PRISM_LOG_INFO("WLR-XDG", "New XDG toplevel registered: title='%s' app_id='%s'",
                   toplevel->title ? toplevel->title : "(untitled)",
                   toplevel->app_id ? toplevel->app_id : "(none)");
    PRISM_LOG_INFO("WLR-XDG", "Client pid=%d authorized shell layer=%u slot=%llu", peer,
                   static_cast<unsigned>(view->shell_spec.layer),
                   static_cast<unsigned long long>(view->shell_spec.slot_key));
    xdg_views_.push_back(std::move(view));
    if (dialog_manager_) {
        dialog_manager_->Attach(xdg_views_.back().get());
    }
}

void WlrServer::HandleXdgMap(WlrXdgView *view)
{
    view->mapped = true;
    if (!RefreshDialogRelation(view)) {
        ArrangeXdgViews();
        return;
    }
    if (view->modal && view->dialog_parent) {
        CloseXdgPopups(view->dialog_parent);
        CancelTouchesForSurface(view->dialog_parent->toplevel->base->surface);
    }
    if (!view->IsShell() && !view->dialog && compositor_) {
        view->managed = compositor_->ManageNativeWindow(
            view->toplevel->app_id ? view->toplevel->app_id : "",
            view->toplevel->title ? view->toplevel->title : "", view->pid, view->instance);
        if (!view->managed) {
            wl_client_post_implementation_error(
                wl_resource_get_client(view->toplevel->base->surface->resource),
                "Prism window capacity exceeded");
            return;
        }
        view->fullscreen = view->toplevel->requested.fullscreen;
        view->maximized = view->toplevel->requested.maximized;
        if (view->managed) {
            view->managed->SetFullscreen(view->fullscreen);
            view->managed->SetMinimumSize(view->toplevel->current.min_width,
                                          view->toplevel->current.min_height);
        }
    }
    if (!view->dialog) {
        NotifyView(view, launch::ControlType::Mapped);
    }
    if (!view->IsShell() && !view->dialog && (overview_active_ || overview_exiting_)) {
        overview_active_ = false;
        overview_exiting_ = false;
        overview_stage_bounds_ = {};
        ClearOverviewGeometries();
    }
    ArrangeXdgViews();
    ReconcileDialogPresentations();
    if (!view->IsShell() && !view->no_focus) {
        FocusXdgView(view);
    } else {
        SynchronizeXdgFocus();
    }
    PRISM_LOG_INFO("WLR-XDG", "Mapped app_id='%s' shell layer=%u pid=%d",
                   view->toplevel->app_id ? view->toplevel->app_id : "",
                   static_cast<unsigned>(view->shell_spec.layer), view->pid);
}

void WlrServer::HandleXdgUnmap(WlrXdgView *view)
{
    CloseDialogPresentation(view);
    DropWorkspaceViewTransition(view);
    CloseXdgDialogs(view);
    CloseXdgPopups(view);
    if (group_geometry_ && group_geometry_->ForView(view)) {
        group_geometry_.reset();
    }
    EraseSurfaceGeometry(view);
    EraseOverviewGeometry(view);

    if (!view->dialog) {
        layout_controls_.Revoke({view->instance});
    }
    view->mapped = false;
    view->visible = false;
    HandleShellUnavailable(view->IsShell());
    if (!view->dialog) {
        NotifyView(view, launch::ControlType::Unmapped);
    }
    wlr_scene_node_set_enabled(&view->scene_tree->node, false);
    if (view->managed && compositor_) {
        compositor_->DestroyWindow(view->managed);
        view->managed.reset();
    }
    if (focused_xdg_view_ == view) {
        focused_xdg_view_ = nullptr;
        wlr_seat_keyboard_notify_clear_focus(seat_);
    }
    if (seat_->pointer_state.focused_surface == view->toplevel->base->surface) {
        wlr_seat_pointer_notify_clear_focus(seat_);
    }
    ArrangeXdgViews();
    SynchronizeXdgFocus();
}

void WlrServer::HandleXdgDestroy(WlrXdgView *view)
{
    CloseDialogPresentation(view);
    DropWorkspaceViewTransition(view);
    CloseXdgDialogs(view);
    CloseXdgPopups(view);
    if (group_geometry_ && group_geometry_->ForView(view)) {
        group_geometry_.reset();
    }
    EraseSurfaceGeometry(view);
    EraseOverviewGeometry(view);
    if (!view->dialog) {
        layout_controls_.Revoke({view->instance});
    }
    if (view->managed && compositor_) {
        compositor_->DestroyWindow(view->managed);
        view->managed.reset();
    }
    if (focused_xdg_view_ == view) {
        focused_xdg_view_ = nullptr;
        wlr_seat_keyboard_notify_clear_focus(seat_);
    }
    auto it = std::find_if(xdg_views_.begin(), xdg_views_.end(),
                           [view](const auto &item) { return item.get() == view; });
    if (it != xdg_views_.end()) {
        const bool was_shell = view->IsShell();
        xdg_views_.erase(it);
        HandleShellUnavailable(was_shell);
    }
    ArrangeXdgViews();
    SynchronizeXdgFocus();
}

void WlrServer::SetXdgFullscreen(WlrXdgView *view, bool enabled)
{
    if (!view || view->IsShell() || view->dialog) {
        return;
    }
    if (view->fullscreen == enabled) {
        return;
    }
    CloseXdgPopups(view);
    DropWorkspaceViewTransition(view);
    group_geometry_.reset();
    std::unique_ptr<SurfaceGeometry> motion;
    for (auto it = surface_geometries_.begin(); it != surface_geometries_.end(); ++it) {
        if (*it && (*it)->View() == view) {
            motion = std::move(*it);
            surface_geometries_.erase(it);
            break;
        }
    }
    wlr_box committed{};
    wlr_xdg_surface_get_geometry(view->toplevel->base, &committed);
    const auto from = motion ? motion->Submitted()
                             : contracts::LogicalRect{double(view->x), double(view->y),
                                                      double(std::max(1, committed.width)),
                                                      double(std::max(1, committed.height))};
    const auto from_style =
        motion ? motion->Decoration()
               : ResolveDecoration(theme_snapshot_.get(), view == focused_xdg_view_,
                                   view->fullscreen, false)
                     .style;
    if (motion) {
        motion->Restore();
        view->presentation.reset();
    }

    view->fullscreen = enabled;
    if (view->managed) {
        view->managed->SetFullscreen(enabled);
    }
    wlr_xdg_toplevel_set_fullscreen(view->toplevel, enabled);
    if (enabled) {
        FocusXdgView(view);
    }
    ArrangeXdgViews();
    const auto *spec = (theme_snapshot_ && !contracts::IsReducedMotion(theme_snapshot_->motion))
                           ? contracts::FindMotion(theme_snapshot_->motion, "window.geometry")
                           : nullptr;
    if (spec && !contracts::IsInstantTransition(*spec) && view->mapped && view->visible &&
        outputs_.size() == 1) {
        if (!motion) {
            motion = std::make_unique<SurfaceGeometry>(view);
        }
        CancelTouchesForSurface(view->toplevel->base->surface);
        motion->Start(from,
                      {double(view->x), double(view->y), double(view->width), double(view->height)},
                      from_style,
                      ResolveDecoration(theme_snapshot_.get(), view == focused_xdg_view_,
                                        view->fullscreen, false)
                          .style,
                      *spec);
        if (surface_geometries_.size() >= kMaxSurfaceGeometries) {
            surface_geometries_.erase(surface_geometries_.begin());
        }
        surface_geometries_.push_back(std::move(motion));
        wlr_scene_node_raise_to_top(&view->scene_tree->node);
        ScheduleFrames(FrameReason::Layout);
    }
}

void WlrServer::HandleXdgMaximize(WlrXdgView *view)
{
    if (!view || !view->toplevel || view->IsShell()) {
        return;
    }
    if (view->dialog) {
        wlr_xdg_toplevel_set_maximized(view->toplevel, false);
        wlr_xdg_toplevel_set_fullscreen(view->toplevel, false);
        return;
    }
    view->maximized = view->toplevel->requested.maximized;
    wlr_xdg_toplevel_set_maximized(view->toplevel, view->maximized);
    // Maximization keeps the existing tile: tiled clients cannot overlap their
    // neighbours. Explicit fullscreen is a separate, reversible workspace mode.
    SetXdgFullscreen(view, view->toplevel->requested.fullscreen);
}

void WlrServer::ArrangeXdgViews()
{
    const int workspace_slide_dir = CaptureWorkspaceExitTransition();
    if (group_geometry_) {
        group_geometry_->Restore();
    }
    RestoreSurfaceGeometries();
    RestoreOverviewGeometries();
    if (!compositor_) {
        return;
    }
    const auto output = PrimaryLogicalBounds();
    const int width = static_cast<int>(output.width);
    const int height = static_cast<int>(output.height);
    compositor_->SetScreenSize(width, height);
    auto &engine = compositor_->GetTreeEngine();
    ReconcileGroupModes();
    const bool immersive = GroupImmersive();
    auto work_area =
        immersive ? core::Rect{0, 0, float(width), float(height)} : WorkArea(width, height);
    work_area.x += output.x;
    work_area.y += output.y;
    const auto config = CurrentTreeLayout();
    engine.Arrange(work_area, config);
    for (const auto &item : outputs_) {
        wlr_box box{};
        wlr_output_layout_get_box(output_layout_, item->wlr_output, &box);
        wlr_scene_output_set_position(item->scene_output, box.x, box.y);
    }
    const auto active = engine.GetActiveWorkspace();
    WlrXdgView *fullscreen = nullptr;
    for (const auto &view : xdg_views_) {
        if (!view->mapped || !view->managed) {
            continue;
        }
        auto node = engine.FindViewForWindow(view->managed);
        if (node && node->GetWorkspace() == active && view->fullscreen) {
            fullscreen = view.get();
            if (view.get() == focused_xdg_view_) {
                break;
            }
        }
    }
    for (auto &view : xdg_views_) {
        if (view->dialog) {
            continue;
        }
        core::Rect bounds{};
        if (view->IsShell()) {
            bounds = ComputeShellSurfaceRect(view->shell_spec, width, height);
            bounds.x += output.x;
            bounds.y += output.y;
            const bool hidden_by_fs =
                fullscreen &&
                view->shell_spec.HasPolicy(contracts::ShellPolicyFlags::HideInFullscreen);
            const bool hidden_by_imm =
                immersive &&
                view->shell_spec.HasPolicy(contracts::ShellPolicyFlags::HideInImmersive);
            const bool recovery =
                (hidden_by_fs || hidden_by_imm) && recovery_visible_ &&
                view->shell_spec.HasPolicy(contracts::ShellPolicyFlags::RecoveryReveal);
            view->visible = view->mapped && (recovery || (!hidden_by_fs && !hidden_by_imm));
        } else if (view->managed) {
            auto node = engine.FindViewForWindow(view->managed);
            const bool in_workspace = node && node->GetWorkspace() == active;
            view->visible = view->mapped && in_workspace && VisibleInLayout(node) &&
                            (!fullscreen || fullscreen == view.get());
            if (fullscreen == view.get()) {
                bounds = output;
            } else if (node) {
                bounds = node->GetBounds();
            }
            view->managed->SetVisible(view->visible);
        } else {
            view->visible = false;
        }
        if (!view->visible) {
            CloseXdgPopups(view.get());
        }
        wlr_scene_node_set_enabled(&view->scene_tree->node, view->visible);
        if (!view->visible) {
            CancelLayoutControlsForSurface(view->toplevel->base->surface);
            CancelTouchesForSurface(view->toplevel->base->surface);
        }
        if (!view->IsShell() && !view->managed) {
            continue;
        }
        const int x = static_cast<int>(std::round(bounds.x));
        const int y = static_cast<int>(std::round(bounds.y));
        const int w = std::max(1, static_cast<int>(std::round(bounds.width)));
        const int h = std::max(1, static_cast<int>(std::round(bounds.height)));
        if (view->x != x || view->y != y || view->width != w || view->height != h) {
            CloseXdgPopups(view.get());
        }
        view->x = x;
        view->y = y;
        if (view->managed) {
            // Target geometry reports the actual integer XDG configure and
            // scene position. The separate tree tile can retain fractional bounds.
            view->managed->SetBounds({float(x), float(y), float(w), float(h)});
        }
        wlr_scene_node_set_position(&view->scene_tree->node, x, y);
        if (view->IsShell() &&
            view->shell_spec.HasPolicy(contracts::ShellPolicyFlags::RecoveryReveal)) {
            wlr_box clip{};
            wlr_xdg_surface_get_geometry(view->toplevel->base, &clip);
            clip.width = w;
            clip.height = h;
            wlr_scene_subsurface_tree_set_clip(&view->scene_tree->node,
                                               recovery_visible_ ? &clip : nullptr);
        }
        // Pure topology swaps can move a view without asking the client to
        // resize or commit. Keep the committed size and displayed origin current.
        UpdateCommittedGeometry(view.get());
        if (view->width != w || view->height != h) {
            view->width = w;
            view->height = h;
            SubmitXdgSize(view.get());
        }
        if (!view->IsShell()) {
            const std::uint32_t edges =
                view->fullscreen ? 0
                                 : WLR_EDGE_TOP | WLR_EDGE_BOTTOM | WLR_EDGE_LEFT | WLR_EDGE_RIGHT;
            if (edges != view->tiled_edges) {
                view->tiled_edges = edges;
                wlr_xdg_toplevel_set_tiled(view->toplevel, edges);
            }
        }
    }
    ArrangeXdgDialogs();
    if (group_geometry_ && !group_geometry_->ValidTarget()) {
        group_geometry_.reset();
    }
    std::erase_if(surface_geometries_,
                  [](const auto &motion) { return !motion || !motion->ValidTarget(); });
    if (overview_active_) {
        RefreshOverviewGeometries(false, workspace_slide_dir);
    } else if (workspace_slide_dir != 0) {
        StartWorkspaceEnterTransition(workspace_slide_dir);
    }
    InvalidateLayoutSnapshot();
    UpdateXdgPointerFocus(static_cast<uint32_t>(core::CurrentTimeNs() / 1000000));
    InvalidateEffects();
    ScheduleFrames(FrameReason::Layout);
}

void WlrServer::SynchronizeXdgFocus()
{
    if (!compositor_) {
        return;
    }
    compositor_->SynchronizeFocus();
    const auto win = compositor_->GetTreeEngine().GetFocusedWindow();
    if (focused_xdg_view_ && focused_xdg_view_->dialog && focused_xdg_view_->mapped &&
        focused_xdg_view_->visible && !focused_xdg_view_->dialog_orphaned &&
        (!focused_xdg_view_->dialog_parent || focused_xdg_view_->dialog_parent->managed == win)) {
        FocusXdgView(focused_xdg_view_);
        return;
    }
    for (auto &view : xdg_views_) {
        if (win && view->managed == win && view->visible) {
            FocusXdgView(view.get());
            return;
        }
    }
    if (focused_xdg_view_ && focused_xdg_view_->toplevel) {
        wlr_xdg_toplevel_set_activated(focused_xdg_view_->toplevel, false);
    }
    focused_xdg_view_ = nullptr;
    wlr_seat_keyboard_notify_clear_focus(seat_);
    InvalidateEffects();
    InvalidateLayoutSnapshot();
}

void WlrServer::FocusStandaloneDialog(WlrXdgView *view)
{
    if (!view->visible) {
        return;
    }

    const bool changed = focused_xdg_view_ != view;
    if (focused_xdg_view_ && changed && focused_xdg_view_->toplevel) {
        wlr_xdg_toplevel_set_activated(focused_xdg_view_->toplevel, false);
    }
    focused_xdg_view_ = view;
    InvalidateLayoutSnapshot();
    wlr_scene_node_raise_to_top(&view->scene_tree->node);
    if (changed) {
        InvalidateEffects();
        wlr_xdg_toplevel_set_activated(view->toplevel, true);
    }
    if (auto *keyboard = wlr_seat_get_keyboard(seat_);
        keyboard && !wlr_seat_keyboard_has_grab(seat_) &&
        (changed || seat_->keyboard_state.focused_surface != view->toplevel->base->surface)) {
        wlr_seat_keyboard_notify_enter(seat_, view->toplevel->base->surface, keyboard->keycodes,
                                       keyboard->num_keycodes, &keyboard->modifiers);
    }
}

void WlrServer::FocusXdgView(WlrXdgView *view)
{
    view = DialogFocusTarget(view);
    if (!view || !view->mapped || view->IsShell() || view->dialog_orphaned || view->no_focus) {
        return;
    }
    if (view->dialog && !view->dialog_parent) {
        FocusStandaloneDialog(view);
        return;
    }
    auto *owner = view->dialog ? view->dialog_parent : view;
    if (!owner || !owner->managed) {
        return;
    }
    if (group_geometry_ && focused_xdg_view_ != view) {
        group_geometry_.reset();
    }
    const auto node = compositor_->GetTreeEngine().FindViewForWindow(owner->managed);
    if (!node) {
        return;
    }
    // Activating an existing instance switches to its actual workspace.
    bool rearrange = node->GetWorkspace() != compositor_->GetTreeEngine().GetActiveWorkspace();
    for (auto &other : xdg_views_) {
        if (other.get() == owner || !other->managed || !other->fullscreen) {
            continue;
        }
        const auto other_node = compositor_->GetTreeEngine().FindViewForWindow(other->managed);
        if (other_node && other_node->GetWorkspace() == node->GetWorkspace()) {
            EraseSurfaceGeometry(other.get());
            other->fullscreen = false;
            other->managed->SetFullscreen(false);
            wlr_xdg_toplevel_set_fullscreen(other->toplevel, false);
            rearrange = true;
        }
    }
    compositor_->GetTreeEngine().SetFocusedWindow(owner->managed);
    compositor_->SynchronizeFocus();
    if (rearrange) {
        ArrangeXdgViews();
    }
    if (!view->visible) {
        return;
    }
    const bool changed = focused_xdg_view_ != view;
    if (focused_xdg_view_ && changed && focused_xdg_view_->toplevel) {
        wlr_xdg_toplevel_set_activated(focused_xdg_view_->toplevel, false);
    }
    focused_xdg_view_ = view;
    InvalidateLayoutSnapshot();
    wlr_scene_node_raise_to_top(&owner->scene_tree->node);
    for (const auto &dialog : xdg_views_) {
        if (dialog->dialog_parent == owner && dialog->visible) {
            wlr_scene_node_raise_to_top(&dialog->scene_tree->node);
        }
    }
    wlr_scene_node_raise_to_top(&view->scene_tree->node);
    if (changed) {
        InvalidateEffects();
    }
    if (changed) {
        wlr_xdg_toplevel_set_activated(view->toplevel, true);
    }
    if (auto *keyboard = wlr_seat_get_keyboard(seat_);
        keyboard && !wlr_seat_keyboard_has_grab(seat_) &&
        (changed || seat_->keyboard_state.focused_surface != view->toplevel->base->surface)) {
        wlr_seat_keyboard_notify_enter(seat_, view->toplevel->base->surface, keyboard->keycodes,
                                       keyboard->num_keycodes, &keyboard->modifiers);
    }
}

SurfaceGeometry *WlrServer::FindSurfaceGeometry(const WlrXdgView *view) const noexcept
{
    if (!view || (surface_geometries_.empty() && overview_geometries_.empty())) {
        return nullptr;
    }
    for (const auto &motion : surface_geometries_) {
        if (motion && motion->View() == view) {
            return motion.get();
        }
    }
    return FindOverviewGeometry(view);
}

SurfaceGeometry *WlrServer::FindSurfaceGeometryForSurface(wlr_surface *surface) const noexcept
{
    if (!surface || (surface_geometries_.empty() && overview_geometries_.empty())) {
        return nullptr;
    }
    if (!surface_geometries_.empty()) {
        auto *root = wlr_surface_get_root_surface(surface);
        for (const auto &motion : surface_geometries_) {
            if (motion && motion->View() && motion->View()->toplevel &&
                motion->View()->toplevel->base->surface == root) {
                return motion.get();
            }
        }
    }
    return FindOverviewGeometryForSurface(surface);
}

SurfaceGeometry *WlrServer::FindSurfaceGeometryForNode(const wlr_scene_node *node) const noexcept
{
    if (!node || (surface_geometries_.empty() && overview_geometries_.empty())) {
        return nullptr;
    }
    for (const auto &motion : surface_geometries_) {
        if (motion && motion->View() && motion->View()->scene_tree &&
            &motion->View()->scene_tree->node == node) {
            return motion.get();
        }
    }
    return FindOverviewGeometryForNode(node);
}

bool WlrServer::HasSurfaceGeometries() const noexcept
{
    return !surface_geometries_.empty();
}

bool WlrServer::SurfaceGeometriesNeedFrame() const noexcept
{
    for (const auto &motion : surface_geometries_) {
        if (motion && motion->NeedsFrame()) {
            return true;
        }
    }
    return false;
}

void WlrServer::RestoreSurfaceGeometries() noexcept
{
    for (const auto &motion : surface_geometries_) {
        if (motion) {
            motion->Restore();
        }
    }
}

void WlrServer::EraseSurfaceGeometry(const WlrXdgView *view) noexcept
{
    if (!view || surface_geometries_.empty()) {
        return;
    }
    std::erase_if(surface_geometries_,
                  [view](const auto &motion) { return !motion || motion->View() == view; });
}

void WlrServer::ClearSurfaceGeometries() noexcept
{
    surface_geometries_.clear();
}

} // namespace prism::wm
