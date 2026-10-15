#include "wlr_server_internal.hpp"

namespace prism::wm {
namespace {
wl_client *ViewClient(const WlrXdgView *view)
{
    return view && view->toplevel && view->toplevel->base->surface->resource
               ? wl_resource_get_client(view->toplevel->base->surface->resource)
               : nullptr;
}

} // namespace

WlrXdgView *WlrServer::ActiveModalDialog(WlrXdgView *parent) const
{
    for (const auto &view : xdg_views_) {
        if (view->dialog_parent == parent && view->modal && view->mapped &&
            !view->dialog_orphaned) {
            return view.get();
        }
    }
    return nullptr;
}

WlrXdgView *WlrServer::DialogFocusTarget(WlrXdgView *view) const
{
    auto *modal = view ? ActiveModalDialog(view) : nullptr;
    return modal ? modal : view;
}

bool WlrServer::DialogInputAllowed(WlrXdgView *view) const
{
    return !view || (view->mapped && view->visible && !view->dialog_orphaned &&
                     !ActiveModalDialog(view) && DialogPresentationInputAllowed(view));
}

bool WlrServer::RefreshDialogRelation(WlrXdgView *view)
{
    if (!view || !view->toplevel || view->shell_role) {
        return true;
    }

    const auto *native_parent = view->toplevel->parent;
    WlrXdgView *parent{};
    if (native_parent) {
        const auto found =
            std::find_if(xdg_views_.begin(), xdg_views_.end(), [native_parent](const auto &item) {
                return item->toplevel == native_parent;
            });
        if (found != xdg_views_.end()) {
            parent = found->get();
        }
    }
    bool valid =
        !native_parent ||
        (parent && parent != view && parent->mapped && !parent->shell_role && !parent->dialog &&
         !parent->toplevel->parent && ViewClient(parent) == ViewClient(view));
    auto *ancestor = view->toplevel->parent;
    for (std::size_t depth = 0; ancestor; ++depth) {
        if (ancestor == view->toplevel || depth >= xdg_views_.size()) {
            valid = false;
            break;
        }
        ancestor = ancestor->parent;
    }

    const bool was_dialog = view->dialog;
    view->dialog = native_parent != nullptr || (was_dialog && view->dialog_orphaned);
    view->dialog_parent = valid ? parent : nullptr;
    view->dialog_orphaned = !valid;
    view->modal = false;
    if (valid && parent && view->dialog_hint && view->modal_hint) {
        auto *active = ActiveModalDialog(parent);
        if (active) {
            view->dialog_orphaned = true;
            valid = false;
        } else {
            view->modal = true;
        }
    }

    if (view->dialog && view->managed && compositor_) {
        compositor_->DestroyWindow(view->managed);
        view->managed.reset();
    }
    if (valid && parent) {
        view->instance = parent->instance;
        view->fullscreen = false;
        view->maximized = false;
    } else if (valid && !view->dialog) {
        view->instance = view->authorized_instance;
        if (was_dialog && view->mapped && compositor_ && !view->managed) {
            view->managed = compositor_->ManageNativeWindow(
                view->toplevel->app_id ? view->toplevel->app_id : "",
                view->toplevel->title ? view->toplevel->title : "", view->pid, view->instance);
            if (!view->managed) {
                valid = false;
                view->dialog_orphaned = true;
            }
        }
    }
    if (!valid) {
        wlr_xdg_toplevel_send_close(view->toplevel);
    }
    return valid;
}

void WlrServer::HandleXdgParentChanged(WlrXdgView *view)
{
    RefreshDialogRelation(view);
    if (view->modal && view->dialog_parent) {
        CloseXdgPopups(view->dialog_parent);
        CancelTouchesForSurface(view->dialog_parent->toplevel->base->surface);
        if (dragged_xdg_view_ == view->dialog_parent) {
            dragged_xdg_view_ = nullptr;
        }
    }
    ArrangeXdgViews();
    ReconcileDialogPresentations();
    if (view->mapped && view->visible) {
        if (view->modal || focused_xdg_view_ == view) {
            FocusXdgView(view);
        }
    }
    SynchronizeXdgFocus();
}

void WlrServer::ArrangeXdgDialogs()
{
    for (auto &item : xdg_views_) {
        auto *view = item.get();
        if (!view->dialog) {
            continue;
        }

        auto *parent = view->dialog_parent;
        const bool parent_ready = parent && parent->mapped && !view->dialog_orphaned;
        view->visible = view->mapped && parent_ready && parent->visible;
        wlr_scene_node_set_enabled(&view->scene_tree->node, view->visible);
        if (!view->visible) {
            CloseXdgPopups(view);
            CancelTouchesForSurface(view->toplevel->base->surface);
        }
        if (!parent_ready || !view->toplevel->base->initialized) {
            continue;
        }

        wlr_box output{};
        auto *target = wlr_output_layout_output_at(output_layout_, parent->x + parent->width / 2.0,
                                                   parent->y + parent->height / 2.0);
        wlr_output_layout_get_box(output_layout_, target, &output);
        wlr_box geometry{};
        wlr_xdg_surface_get_geometry(view->toplevel->base, &geometry);
        const int width = view->mapped ? std::max(1, geometry.width) : view->width;
        const int height = view->mapped ? std::max(1, geometry.height) : view->height;
        const int x = std::clamp(parent->x + (parent->width - width) / 2, output.x,
                                 output.x + std::max(0, output.width - width));
        const int y = std::clamp(parent->y + (parent->height - height) / 2, output.y,
                                 output.y + std::max(0, output.height - height));
        if (view->x != x || view->y != y || view->width != width || view->height != height) {
            CloseXdgPopups(view);
        }
        view->x = x;
        view->y = y;
        view->width = width;
        view->height = height;
        wlr_scene_node_set_position(&view->scene_tree->node, x, y);
        if (view->visible) {
            wlr_scene_node_place_above(&view->scene_tree->node, &parent->scene_tree->node);
        }
        if (view->tiled_edges) {
            view->tiled_edges = 0;
            wlr_xdg_toplevel_set_tiled(view->toplevel, 0);
        }
        if (view->toplevel->base->initial_commit) {
            // A dialog chooses its content size. Window motion changes only WM
            // presentation and never drives client resizes on animation frames.
            view->size_configure = wlr_xdg_toplevel_set_size(view->toplevel, 0, 0);
        }
    }
}

void WlrServer::CloseXdgDialogs(WlrXdgView *parent)
{
    for (auto &view : xdg_views_) {
        if (view->dialog_parent != parent) {
            continue;
        }
        CloseXdgPopups(view.get());
        view->dialog_parent = nullptr;
        view->dialog_orphaned = true;
        view->modal = false;
        view->visible = false;
        CancelTouchesForSurface(view->toplevel->base->surface);
        wlr_scene_node_set_enabled(&view->scene_tree->node, false);
        wlr_xdg_toplevel_send_close(view->toplevel);
    }
}
} // namespace prism::wm
