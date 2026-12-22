#include "wlr_server_internal.hpp"

namespace prism::wm {
namespace {
wl_client *ViewClient(const WlrXdgView *view)
{
    return view && view->toplevel && view->toplevel->base->surface->resource
               ? wl_resource_get_client(view->toplevel->base->surface->resource)
               : nullptr;
}

bool IsForeignParentLink(const wlr_xdg_foreign_v2 *foreign, const WlrXdgView *parent,
                         const WlrXdgView *child)
{
    if (!foreign || !parent || !child || !parent->toplevel || !child->toplevel) {
        return false;
    }

    auto *parent_surface = parent->toplevel->base->surface;
    auto *child_client = ViewClient(child);
    if (!parent_surface || !child_client) {
        return false;
    }

    wlr_xdg_imported_v2 *imported = nullptr;
    wl_list_for_each(imported, &foreign->importer.objects, link)
    {
        if (imported->exported && imported->exported->surface == parent_surface &&
            imported->resource && wl_resource_get_client(imported->resource) == child_client) {
            return true;
        }
    }
    return false;
}

constexpr std::size_t kMaxDialogDepth = 4;
constexpr int kDesktopNotifyMarginX = 0;
constexpr int kDesktopNotifyMarginTop = 0;
constexpr int kParentToastMarginBottom = 34;
constexpr int kWorkAreaToastMarginBottom = 12;

struct OverlayPlacementRule {
    std::string_view app_id;
    OverlayAnchor anchor;
    bool no_focus;
};

constexpr std::array<OverlayPlacementRule, 2> kOverlayPlacementRules = {{
    {"prism.notify.desktop", OverlayAnchor::WorkAreaTopRight, true},
    {"prism.notify.toast", OverlayAnchor::ParentBottomCenter, true},
}};

void ApplyOverlayRole(WlrXdgView *view, wlr_scene_tree *chrome_tree)
{
    view->overlay_anchor = OverlayAnchor::Center;
    view->no_focus = false;
    if (!view->dialog || view->modal || !view->toplevel || !view->toplevel->app_id) {
        return;
    }

    const std::string_view app_id(view->toplevel->app_id);
    for (const auto &rule : kOverlayPlacementRules) {
        if (rule.app_id == app_id) {
            view->overlay_anchor = rule.anchor;
            view->no_focus = rule.no_focus;
            if (chrome_tree && view->scene_tree) {
                wlr_scene_node_reparent(&view->scene_tree->node, chrome_tree);
            }
            return;
        }
    }
}

std::pair<int, int> ComputeOverlayOrigin(OverlayAnchor anchor, const wlr_box &work,
                                         const WlrXdgView *parent, int width, int height) noexcept
{
    switch (anchor) {
    case OverlayAnchor::WorkAreaTopRight:
        return {work.x + work.width - width - kDesktopNotifyMarginX,
                work.y + kDesktopNotifyMarginTop};
    case OverlayAnchor::ParentBottomCenter:
        if (parent) {
            return {parent->x + (parent->width - width) / 2,
                    parent->y + parent->height - height - kParentToastMarginBottom};
        }
        return {work.x + (work.width - width) / 2,
                work.y + work.height - height - kWorkAreaToastMarginBottom};
    case OverlayAnchor::Center:
        break;
    }

    if (parent) {
        return {parent->x + (parent->width - width) / 2, parent->y + (parent->height - height) / 2};
    }
    return {work.x + (work.width - width) / 2, work.y + (work.height - height) / 2};
}

std::size_t DialogChainDepth(const WlrXdgView *view) noexcept
{
    std::size_t depth = 0;
    for (const WlrXdgView *cur = view; cur && cur->dialog_parent && depth <= kMaxDialogDepth;
         cur = cur->dialog_parent) {
        ++depth;
    }
    return depth;
}

bool HasParentCycle(const wlr_xdg_toplevel *toplevel, std::size_t max_depth)
{
    auto *ancestor = toplevel->parent;
    for (std::size_t depth = 0; ancestor; ++depth) {
        if (ancestor == toplevel || depth >= max_depth) {
            return true;
        }
        ancestor = ancestor->parent;
    }
    return false;
}

} // namespace

WlrXdgView *WlrServer::FindXdgViewByToplevel(const wlr_xdg_toplevel *toplevel) const
{
    if (!toplevel) {
        return nullptr;
    }

    const auto found =
        std::find_if(xdg_views_.begin(), xdg_views_.end(),
                     [toplevel](const auto &item) { return item->toplevel == toplevel; });
    return found != xdg_views_.end() ? found->get() : nullptr;
}

bool WlrServer::ValidateDialogParent(const WlrXdgView *view, const WlrXdgView *parent) const
{
    if (!parent || parent == view || !parent->mapped || parent->shell_role ||
        parent->dialog_orphaned || !parent->toplevel) {
        return false;
    }
    if (DialogChainDepth(parent) + 1 >= kMaxDialogDepth) {
        return false;
    }

    if (ViewClient(parent) == ViewClient(view)) {
        return true;
    }
    return IsForeignParentLink(foreign_v2_, parent, view);
}

wlr_box WlrServer::DialogWorkArea(wlr_output *target) const
{
    wlr_box output{};
    if (target && output_layout_) {
        wlr_output_layout_get_box(output_layout_, target, &output);
    } else {
        const auto primary = PrimaryLogicalBounds();
        output = {static_cast<int>(std::round(primary.x)), static_cast<int>(std::round(primary.y)),
                  std::max(1, static_cast<int>(std::round(primary.width))),
                  std::max(1, static_cast<int>(std::round(primary.height)))};
    }

    if (output.width <= 0 || output.height <= 0) {
        return output;
    }
    const bool is_primary = !target || outputs_.empty() || target == outputs_.front()->wlr_output;
    if (!is_primary || GroupImmersive()) {
        return output;
    }

    const core::Rect usable = theme_.WorkArea(output.width, output.height);
    const int work_x = output.x + static_cast<int>(std::round(usable.x));
    const int work_y = output.y + static_cast<int>(std::round(usable.y));
    const int work_w = std::max(1, static_cast<int>(std::round(usable.width)));
    const int work_h = std::max(1, static_cast<int>(std::round(usable.height)));
    return {work_x, work_y, work_w, work_h};
}

WlrXdgView *WlrServer::ActiveModalDialog(WlrXdgView *parent) const
{
    WlrXdgView *current = parent;
    WlrXdgView *topmost = nullptr;
    for (std::size_t depth = 0; current && depth < kMaxDialogDepth; ++depth) {
        WlrXdgView *child_modal = nullptr;
        for (const auto &view : xdg_views_) {
            if (view->dialog_parent == current && view->modal && view->mapped &&
                !view->dialog_orphaned) {
                child_modal = view.get();
                break;
            }
        }
        if (!child_modal) {
            break;
        }
        topmost = child_modal;
        current = child_modal;
    }
    return topmost;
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
    if (native_parent) {
        view->had_dialog_parent = true;
    }

    WlrXdgView *parent = FindXdgViewByToplevel(native_parent);
    bool valid = true;
    if (native_parent) {
        valid = ValidateDialogParent(view, parent) &&
                !HasParentCycle(view->toplevel, xdg_views_.size());
    } else if (view->had_dialog_parent) {
        valid = false;
    }

    const bool was_dialog = view->dialog;
    const bool standalone_dialog = !native_parent && !view->had_dialog_parent && view->dialog_hint;
    view->dialog =
        native_parent != nullptr || standalone_dialog || (was_dialog && view->dialog_orphaned);
    view->dialog_parent = (valid && native_parent) ? parent : nullptr;
    view->dialog_orphaned = !valid;
    view->modal = false;

    if (valid && parent && view->dialog_hint && view->modal_hint) {
        if (ActiveModalDialog(parent)) {
            view->dialog_orphaned = true;
            valid = false;
        } else {
            view->modal = true;
        }
    } else if (valid && standalone_dialog && view->modal_hint) {
        view->modal = true;
    }

    if (view->dialog && view->managed && compositor_) {
        compositor_->DestroyWindow(view->managed);
        view->managed.reset();
    }

    if (valid && parent) {
        view->instance =
            ViewClient(parent) == ViewClient(view) ? parent->instance : view->authorized_instance;
        view->fullscreen = false;
        view->maximized = false;
    } else if (valid && standalone_dialog) {
        view->instance = view->authorized_instance;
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
    } else {
        ApplyOverlayRole(view, chrome_tree_);
    }
    return valid;
}

void WlrServer::HandleXdgParentChanged(WlrXdgView *view)
{
    RefreshDialogRelation(view);
    if (view->modal && view->dialog_parent) {
        CloseXdgPopups(view->dialog_parent);
        CancelTouchesForSurface(view->dialog_parent->toplevel->base->surface);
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

void WlrServer::ArrangeSingleDialog(WlrXdgView *view)
{
    auto *parent = view->dialog_parent;
    const bool standalone = !parent && !view->had_dialog_parent && view->dialog_hint;
    const bool anchor_ready = !view->dialog_orphaned && (standalone || (parent && parent->mapped));
    const bool parent_visible = standalone || (parent && parent->visible);

    view->visible = view->mapped && anchor_ready && parent_visible;
    wlr_scene_node_set_enabled(&view->scene_tree->node, view->visible);
    if (!view->visible) {
        CloseXdgPopups(view);
        CancelTouchesForSurface(view->toplevel->base->surface);
    }
    if (!anchor_ready || !view->toplevel->base->initialized) {
        return;
    }

    wlr_output *target = nullptr;
    if (parent) {
        target = wlr_output_layout_output_at(output_layout_, parent->x + parent->width / 2.0,
                                             parent->y + parent->height / 2.0);
    } else if (!outputs_.empty()) {
        target = outputs_.front()->wlr_output;
    }

    const wlr_box work = DialogWorkArea(target);
    wlr_box geometry{};
    wlr_xdg_surface_get_geometry(view->toplevel->base, &geometry);
    const int width = view->mapped ? std::max(1, geometry.width) : view->width;
    const int height = view->mapped ? std::max(1, geometry.height) : view->height;

    const auto [desired_x, desired_y] =
        ComputeOverlayOrigin(view->overlay_anchor, work, parent, width, height);
    const int x = std::clamp(desired_x, work.x, work.x + std::max(0, work.width - width));
    const int y = std::clamp(desired_y, work.y, work.y + std::max(0, work.height - height));

    if (view->x != x || view->y != y || view->width != width || view->height != height) {
        CloseXdgPopups(view);
    }
    view->x = x;
    view->y = y;
    view->width = width;
    view->height = height;
    wlr_scene_node_set_position(&view->scene_tree->node, x, y);

    if (view->visible) {
        if (parent && !view->no_focus) {
            wlr_scene_node_place_above(&view->scene_tree->node, &parent->scene_tree->node);
        } else {
            wlr_scene_node_raise_to_top(&view->scene_tree->node);
        }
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

void WlrServer::ArrangeXdgDialogs()
{
    for (auto &item : xdg_views_) {
        if (item->dialog) {
            ArrangeSingleDialog(item.get());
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
