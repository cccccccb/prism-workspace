#include "wlr_server_internal.hpp"

namespace prism::wm {
namespace {
constexpr std::string_view kDialogChoreography = "dialog.modal";
constexpr std::string_view kPopupMenuChoreography = "popup.menu";
constexpr std::string_view kPopupPanelChoreography = "popup.panel";

contracts::MotionTransition Transition(const contracts::MotionSet &motion, bool opening)
{
    const auto *value = contracts::FindMotion(motion, opening ? "task.open" : "task.close");
    return value ? *value : contracts::MotionTransition{};
}

contracts::MotionTransition PopupTransition(const contracts::MotionSet &motion, bool opening)
{
    const auto *value = contracts::FindMotion(motion, opening ? "popup.open" : "popup.close");
    return value ? *value : contracts::MotionTransition{};
}

SurfaceProjectionPose Hidden(const contracts::MotionChoreography &choreo)
{
    return {choreo.enter_pose, choreo.projection.value_or(contracts::MotionProjection3D{})};
}

SurfaceProjectionPose RestingPose(const SurfaceProjectionPose &hidden) noexcept
{
    SurfaceProjectionPose pose = hidden;
    pose.plane.translate_x = 0.0;
    pose.plane.translate_y = 0.0;
    pose.plane.scale = 1.0;
    pose.plane.opacity = 1.0;
    pose.projection.rotate_x_degrees = 0.0;
    return pose;
}

bool IsPointCursorAnchor(const wlr_box &anchor) noexcept
{
    // Wayland xdg-shell represents pointer-anchored context menus as a 1x1 (or 0x0) anchor rect.
    return anchor.width <= 1 && anchor.height <= 1;
}

double OutputScaleAt(wlr_output_layout *layout,
                     const std::vector<std::unique_ptr<WlrOutput>> &outputs, double cx,
                     double cy) noexcept
{
    if (layout) {
        if (auto *out = wlr_output_layout_output_at(layout, cx, cy); out && out->enabled) {
            return std::clamp<double>(out->scale, 1.0, 4.0);
        }
    }
    for (const auto &item : outputs) {
        if (item && item->wlr_output && item->wlr_output->enabled) {
            return std::clamp<double>(item->wlr_output->scale, 1.0, 4.0);
        }
    }
    return 1.0;
}

std::optional<SurfaceProjectionPose> ComputePopupHiddenPose(const WlrXdgPopup &popup,
                                                            const contracts::MotionSet &motion)
{
    const auto &anchor = popup.native->scheduled.rules.anchor_rect;
    const auto &geom = popup.native->current.geometry;
    const bool is_menu = (popup.owner && popup.owner->shell_role ==
                                             static_cast<int>(contracts::WindowRole::Desktop)) ||
                         IsPointCursorAnchor(anchor);

    const auto *choreo = contracts::FindChoreography(motion, is_menu ? kPopupMenuChoreography
                                                                     : kPopupPanelChoreography);
    if (!choreo) {
        return std::nullopt;
    }

    contracts::MotionPose2D pose = choreo->enter_pose;
    const double anchor_cx = anchor.x + anchor.width * 0.5;
    const double anchor_cy = anchor.y + anchor.height * 0.5;
    const double mag_y = std::abs(pose.translate_y);
    const double mag_x = std::abs(pose.translate_x) > 1e-6 ? std::abs(pose.translate_x) : mag_y;

    if (is_menu) {
        pose.origin_x = (geom.x + geom.width <= anchor_cx + 4.0) ? 1.0 : 0.0;
        pose.origin_y = (geom.y + geom.height <= anchor_cy + 4.0) ? 1.0 : 0.0;
        pose.translate_x = 0.0;
        pose.translate_y = pose.origin_y > 0.5 ? mag_y : -mag_y;
    } else if (geom.y + geom.height <= anchor_cy + 4.0) {
        pose.origin_x = 0.5;
        pose.origin_y = 1.0;
        pose.translate_x = 0.0;
        pose.translate_y = mag_y;
    } else if (geom.y >= anchor_cy - 4.0) {
        pose.origin_x = 0.5;
        pose.origin_y = 0.0;
        pose.translate_x = 0.0;
        pose.translate_y = -mag_y;
    } else if (geom.x >= anchor_cx) {
        pose.origin_x = 0.0;
        pose.origin_y = 0.5;
        pose.translate_x = -mag_x;
        pose.translate_y = 0.0;
    } else {
        pose.origin_x = 1.0;
        pose.origin_y = 0.5;
        pose.translate_x = mag_x;
        pose.translate_y = 0.0;
    }

    return SurfaceProjectionPose{pose, {}};
}
} // namespace

void WlrServer::ClearPopupPresentations(bool forget)
{
    popup_exits_.clear();
    popup_projections_.clear();
    if (forget) {
        presented_popups_.clear();
    }
    if (scene_) {
        scene_->direct_scanout = window_projections_.empty() && dialog_exits_.empty() &&
                                 popup_projections_.empty() && popup_exits_.empty() &&
                                 config_.scanout == ScanoutPolicy::Auto;
    }
}

void WlrServer::ClearDialogPresentations(bool forget)
{
    dialog_exits_.clear();
    for (const auto &[view, projection] : window_projections_) {
        if (view->mapped && view->visible) {
            native_presentation_pending_.insert(view);
        }
    }
    window_projections_.clear();
    popup_exits_.clear();
    popup_projections_.clear();
    if (forget) {
        presented_dialogs_.clear();
        presented_popups_.clear();
        native_presentation_pending_.clear();
    }
    if (scene_) {
        scene_->direct_scanout = config_.scanout == ScanoutPolicy::Auto;
    }
}

void WlrServer::ReturnWindowToNative(WlrXdgView *view)
{
    if (window_projections_.contains(view) && view->mapped && view->visible) {
        native_presentation_pending_.insert(view);
    }
    window_projections_.erase(view);
}

void WlrServer::ReconcileDialogPresentations()
{
    std::vector<WlrXdgView *> retired;
    for (const auto &[dialog, parent] : presented_dialogs_) {
        if (!dialog->mapped || !dialog->visible || !dialog->modal ||
            dialog->dialog_parent != parent) {
            retired.push_back(dialog);
        }
    }
    for (auto *dialog : retired) {
        CloseDialogPresentation(dialog, !dialog->mapped);
    }

    const auto *choreography =
        theme_snapshot_ ? contracts::FindChoreography(theme_snapshot_->motion, kDialogChoreography)
                        : nullptr;
    if (!theme_snapshot_ || !choreography || contracts::IsReducedMotion(theme_snapshot_->motion)) {
        ClearDialogPresentations();
        for (const auto &item : xdg_views_) {
            auto *dialog = item.get();
            if (dialog->mapped && dialog->visible && dialog->modal && dialog->dialog_parent) {
                presented_dialogs_.try_emplace(dialog, dialog->dialog_parent);
            }
        }
        return;
    }

    if (projection_theme_generation_ != theme_snapshot_->generation || outputs_.size() != 1 ||
        (outputs_.size() == 1 && outputs_.front()->wlr_output->scale != 1) || group_geometry_ ||
        HasSurfaceGeometries()) {
        // Material/environment changes return to Native. Existing dialogs do
        // not replay entrance merely because the user changed the theme.
        ClearDialogPresentations();
        projection_theme_generation_ = theme_snapshot_->generation;
    }

    const auto &motion = theme_snapshot_->motion;
    const auto spec = Transition(motion, true);
    const auto &geometry = *choreography;
    for (const auto &item : xdg_views_) {
        auto *dialog = item.get();
        auto *parent = dialog->dialog_parent;
        if (!dialog->mapped || !dialog->visible || !dialog->modal || !parent ||
            presented_dialogs_.contains(dialog)) {
            continue;
        }
        // Remember a Native fallback too: repeatedly attempting an unsupported
        // role every output frame would turn failure into unbounded work.
        presented_dialogs_.emplace(dialog, parent);
        std::erase_if(dialog_exits_,
                      [parent](const DialogExit &exit) { return exit.parent == parent; });
        const std::size_t required = window_projections_.contains(parent) ? 1 : 2;
        if (contracts::IsInstantTransition(spec) || outputs_.size() != 1 ||
            outputs_.front()->wlr_output->scale != 1 || group_geometry_ || HasSurfaceGeometries() ||
            window_projections_.size() + required > 4) {
            continue;
        }

        auto panel = std::make_unique<SurfaceProjection>(
            renderer_, offscreen_allocator_ ? offscreen_allocator_ : allocator_);
        auto panel_open = Hidden(geometry);
        panel_open.plane.translate_x = panel_open.plane.translate_y = 0;
        panel_open.plane.scale = panel_open.plane.opacity = 1;
        panel_open.projection.rotate_x_degrees = 0;
        if (!panel->Start(dialog, surface_effects_.get(), Hidden(geometry), panel_open, spec)) {
            continue;
        }
        window_projections_[dialog] = std::move(panel);

        const SurfaceProjectionPose owner{geometry.background_pose, {}};
        auto existing = window_projections_.find(parent);
        if (existing != window_projections_.end()) {
            if (!existing->second->Retarget(owner, spec)) {
                ReturnWindowToNative(parent);
                ReturnWindowToNative(dialog);
            }
        } else {
            auto background = std::make_unique<SurfaceProjection>(
                renderer_, offscreen_allocator_ ? offscreen_allocator_ : allocator_);
            auto resting = owner;
            resting.plane.translate_x = resting.plane.translate_y = 0;
            resting.plane.scale = resting.plane.opacity = 1;
            if (background->Start(parent, surface_effects_.get(), resting, owner, spec)) {
                window_projections_[parent] = std::move(background);
            } else {
                ReturnWindowToNative(dialog);
            }
        }
    }
    scene_->direct_scanout = window_projections_.empty() && dialog_exits_.empty() &&
                             popup_projections_.empty() && popup_exits_.empty() &&
                             config_.scanout == ScanoutPolicy::Auto;
}

void WlrServer::ReconcilePopupPresentations()
{
    if (!theme_snapshot_ || contracts::IsReducedMotion(theme_snapshot_->motion) ||
        outputs_.empty()) {
        ClearPopupPresentations();
        for (const auto &item : xdg_popups_) {
            if (item && item->native && item->native->base && item->native->base->surface &&
                item->native->base->surface->mapped && !item->dismiss_idle) {
                presented_popups_.insert(item.get());
            }
        }
        return;
    }

    const auto &motion = theme_snapshot_->motion;
    const auto spec = PopupTransition(motion, true);
    for (const auto &item : xdg_popups_) {
        auto *popup = item.get();
        if (!popup || popup->dismiss_idle || !popup->tree || !popup->tree->node.enabled ||
            !popup->owner || !popup->owner->mapped || !popup->owner->visible || !popup->native ||
            !popup->native->base || !popup->native->base->surface ||
            !popup->native->base->surface->mapped || !popup->native->base->surface->buffer ||
            presented_popups_.contains(popup)) {
            continue;
        }
        presented_popups_.insert(popup);
        if (contracts::IsInstantTransition(spec) || popup_projections_.size() >= 4) {
            continue;
        }

        const auto hidden = ComputePopupHiddenPose(*popup, motion);
        if (!hidden) {
            continue;
        }
        const auto open = RestingPose(*hidden);
        const double scale =
            OutputScaleAt(output_layout_, outputs_, popup->owner->x + popup->owner->width * 0.5,
                          popup->owner->y + popup->owner->height * 0.5);
        auto projection = std::make_unique<SurfaceProjection>(
            renderer_, offscreen_allocator_ ? offscreen_allocator_ : allocator_, scale);
        if (projection->StartPopup(popup, surface_effects_.get(), *hidden, open, spec)) {
            popup_projections_[popup] = std::move(projection);
        }
    }
    scene_->direct_scanout = window_projections_.empty() && dialog_exits_.empty() &&
                             popup_projections_.empty() && popup_exits_.empty() &&
                             config_.scanout == ScanoutPolicy::Auto;
}

void WlrServer::BeginPopupExitPresentation(WlrXdgPopup *popup)
{
    if (!popup || !presented_popups_.erase(popup)) {
        return;
    }

    const bool can_animate = theme_snapshot_ &&
                             !contracts::IsReducedMotion(theme_snapshot_->motion) &&
                             !outputs_.empty();
    const auto spec = can_animate ? PopupTransition(theme_snapshot_->motion, false)
                                  : contracts::MotionTransition{};

    if (const auto active = popup_projections_.find(popup); active != popup_projections_.end()) {
        auto projection = std::move(active->second);
        popup_projections_.erase(active);
        if (can_animate && !contracts::IsInstantTransition(spec) && popup->native) {
            if (const auto hidden = ComputePopupHiddenPose(*popup, theme_snapshot_->motion)) {
                projection->Freeze();
                if (projection->Retarget(*hidden, spec)) {
                    if (popup_exits_.size() >= 4) {
                        popup_exits_.erase(popup_exits_.begin());
                    }
                    popup_exits_.push_back({popup->owner, std::move(projection)});
                    ScheduleFrames(FrameReason::Layout);
                }
            }
        }
        return;
    }

    if (!can_animate || contracts::IsInstantTransition(spec) || !popup->owner ||
        !popup->owner->mapped || !popup->owner->visible || !popup->tree ||
        !popup->tree->node.enabled || !popup->native) {
        return;
    }

    const auto hidden = ComputePopupHiddenPose(*popup, theme_snapshot_->motion);
    if (!hidden) {
        return;
    }
    const auto open = RestingPose(*hidden);
    const double scale =
        OutputScaleAt(output_layout_, outputs_, popup->owner->x + popup->owner->width * 0.5,
                      popup->owner->y + popup->owner->height * 0.5);
    auto projection = std::make_unique<SurfaceProjection>(
        renderer_, offscreen_allocator_ ? offscreen_allocator_ : allocator_, scale);
    if (projection->StartPopupExit(popup, surface_effects_.get(), open, *hidden, spec)) {
        if (popup_exits_.size() >= 4) {
            popup_exits_.erase(popup_exits_.begin());
        }
        popup_exits_.push_back({popup->owner, std::move(projection)});
        ScheduleFrames(FrameReason::Layout);
    }
}

void WlrServer::DropPopupPresentation(WlrXdgPopup *popup)
{
    if (!popup) {
        return;
    }
    presented_popups_.erase(popup);
    popup_projections_.erase(popup);
    if (scene_) {
        scene_->direct_scanout = window_projections_.empty() && dialog_exits_.empty() &&
                                 popup_projections_.empty() && popup_exits_.empty() &&
                                 config_.scanout == ScanoutPolicy::Auto;
    }
}

void WlrServer::CloseDialogPresentation(WlrXdgView *view, bool exiting)
{
    const auto current = presented_dialogs_.find(view);
    if (current != presented_dialogs_.end()) {
        auto *parent = current->second;
        const auto spec = theme_snapshot_ ? Transition(theme_snapshot_->motion, false)
                                          : contracts::MotionTransition{};
        const auto panel = window_projections_.find(view);
        if (panel != window_projections_.end() && !exiting) {
            ReturnWindowToNative(view);
        } else if (panel != window_projections_.end()) {
            auto projection = std::move(panel->second);
            window_projections_.erase(panel);
            const auto *exit_choreo =
                theme_snapshot_
                    ? contracts::FindChoreography(theme_snapshot_->motion, kDialogChoreography)
                    : nullptr;
            if (exiting && exit_choreo && !contracts::IsReducedMotion(theme_snapshot_->motion) &&
                !contracts::IsInstantTransition(spec)) {
                projection->Freeze();
                if (projection->Retarget(Hidden(*exit_choreo), spec)) {
                    std::erase_if(dialog_exits_, [parent](const DialogExit &exit) {
                        return exit.parent == parent;
                    });
                    if (dialog_exits_.size() < 2) {
                        dialog_exits_.push_back({parent, std::move(projection)});
                    }
                }
            }
        }
        const auto background = window_projections_.find(parent);
        if (background != window_projections_.end()) {
            auto resting = background->second->SubmittedPose();
            resting.plane.translate_x = resting.plane.translate_y = 0;
            resting.plane.scale = resting.plane.opacity = 1;
            resting.projection.rotate_x_degrees = 0;
            if (!background->second->Retarget(resting, spec)) {
                ReturnWindowToNative(parent);
                std::erase_if(dialog_exits_,
                              [parent](const DialogExit &exit) { return exit.parent == parent; });
            }
        }
        presented_dialogs_.erase(current);
    }

    // A disappearing parent retires every related presentation before the
    // native view or its scene nodes can be destroyed.
    std::vector<WlrXdgView *> children;
    for (const auto &[dialog, parent] : presented_dialogs_) {
        if (parent == view) {
            children.push_back(dialog);
        }
    }
    for (auto *dialog : children) {
        ReturnWindowToNative(dialog);
        presented_dialogs_.erase(dialog);
    }
    window_projections_.erase(view);
    if (exiting || !view->mapped || !view->visible) {
        native_presentation_pending_.erase(view);
    }
    std::erase_if(dialog_exits_, [view](const DialogExit &exit) { return exit.parent == view; });
    std::erase_if(popup_exits_, [view](const PopupExit &exit) { return exit.owner == view; });
    InvalidateEffects();
    ScheduleFrames(FrameReason::Layout);
}

bool WlrServer::DialogPresentationsNeedFrame() const noexcept
{
    if (!native_presentation_pending_.empty()) {
        return true;
    }
    for (const auto &[view, projection] : window_projections_) {
        if (projection->NeedsFrame()) {
            return true;
        }
    }
    for (const auto &exit : dialog_exits_) {
        if (exit.projection->NeedsFrame()) {
            return true;
        }
    }
    for (const auto &[popup, projection] : popup_projections_) {
        if (projection->NeedsFrame()) {
            return true;
        }
    }
    for (const auto &exit : popup_exits_) {
        if (exit.projection->NeedsFrame()) {
            return true;
        }
    }
    return false;
}

bool WlrServer::DialogPresentationInputAllowed(WlrXdgView *view) const
{
    const auto projection = window_projections_.find(view);
    return !native_presentation_pending_.contains(view) &&
           (projection == window_projections_.end() || projection->second->Finished());
}

bool WlrServer::PrepareDialogPresentations()
{
    ReconcileDialogPresentations();
    ReconcilePopupPresentations();
    const bool refresh =
        DialogPresentationsNeedFrame() || (surface_effects_ && surface_effects_->NeedsUpdate());
    if (!refresh) {
        return UpdateSurfaceEffects();
    }
    // Effects capture still needs the native logical backdrop when its content
    // changes. Pure animation frames capture saved logical leaves directly.
    if (surface_effects_ && surface_effects_->NeedsUpdate()) {
        for (auto &[view, projection] : window_projections_) {
            projection->RestoreNative();
        }
        for (auto &[popup, projection] : popup_projections_) {
            projection->RestoreNative();
        }
    }
    const bool effects = UpdateSurfaceEffects();
    std::vector<WlrXdgView *> failed;
    for (auto &[view, projection] : window_projections_) {
        if (!projection->Prepare(surface_effects_.get())) {
            failed.push_back(view);
        }
    }
    for (const auto &[dialog, parent] : presented_dialogs_) {
        if (std::find(failed.begin(), failed.end(), dialog) != failed.end() ||
            std::find(failed.begin(), failed.end(), parent) != failed.end()) {
            ReturnWindowToNative(dialog);
            ReturnWindowToNative(parent);
        }
    }
    for (auto *view : failed) {
        ReturnWindowToNative(view);
    }
    for (auto exit = dialog_exits_.begin(); exit != dialog_exits_.end();) {
        const bool parent_failed =
            std::find(failed.begin(), failed.end(), exit->parent) != failed.end();
        if (parent_failed || !exit->projection->Prepare(surface_effects_.get())) {
            ReturnWindowToNative(exit->parent);
            exit = dialog_exits_.erase(exit);
        } else {
            ++exit;
        }
    }
    for (auto entry = popup_projections_.begin(); entry != popup_projections_.end();) {
        if (!entry->second->Prepare(surface_effects_.get())) {
            entry = popup_projections_.erase(entry);
        } else {
            ++entry;
        }
    }
    for (auto exit = popup_exits_.begin(); exit != popup_exits_.end();) {
        if (!exit->projection->Prepare(surface_effects_.get())) {
            exit = popup_exits_.erase(exit);
        } else {
            ++exit;
        }
    }
    return effects;
}

void WlrServer::SubmitDialogPresentations(bool success)
{
    if (success) {
        auto pending = std::move(native_presentation_pending_);
        native_presentation_pending_.clear();
        for (auto *view : pending) {
            if (!focused_xdg_view_ && view->mapped && view->visible) {
                FocusXdgView(view);
            }
        }
    }
    for (auto entry = window_projections_.begin(); entry != window_projections_.end();) {
        const bool finished = entry->second->SubmittedFrame(success);
        const bool parent =
            std::any_of(presented_dialogs_.begin(), presented_dialogs_.end(),
                        [view = entry->first](const auto &item) { return item.second == view; });
        if (finished && !parent && !presented_dialogs_.contains(entry->first)) {
            auto *restored = entry->first;
            entry = window_projections_.erase(entry);
            InvalidateEffects();
            if (!focused_xdg_view_ && restored->mapped && restored->visible) {
                FocusXdgView(restored);
            }
        } else {
            ++entry;
        }
    }
    std::erase_if(dialog_exits_,
                  [success](DialogExit &exit) { return exit.projection->SubmittedFrame(success); });
    for (auto entry = popup_projections_.begin(); entry != popup_projections_.end();) {
        if (entry->second->SubmittedFrame(success)) {
            entry = popup_projections_.erase(entry);
            InvalidateEffects();
        } else {
            ++entry;
        }
    }
    std::erase_if(popup_exits_,
                  [success](PopupExit &exit) { return exit.projection->SubmittedFrame(success); });
    scene_->direct_scanout = window_projections_.empty() && dialog_exits_.empty() &&
                             popup_projections_.empty() && popup_exits_.empty() &&
                             config_.scanout == ScanoutPolicy::Auto;
}
} // namespace prism::wm
