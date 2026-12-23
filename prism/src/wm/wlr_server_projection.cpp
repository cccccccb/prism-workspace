#include "wlr_server_internal.hpp"

namespace prism::wm {
namespace {
constexpr std::string_view kDialogChoreography = "dialog.modal";

contracts::MotionTransition Transition(const contracts::MotionSet &motion, bool opening)
{
    const auto *value = contracts::FindMotion(motion, opening ? "task.open" : "task.close");
    return value ? *value : contracts::MotionTransition{};
}

SurfaceProjectionPose Hidden(const contracts::MotionChoreography &choreo)
{
    return {choreo.enter_pose, choreo.projection.value_or(contracts::MotionProjection3D{})};
}
} // namespace

void WlrServer::ClearDialogPresentations(bool forget)
{
    dialog_exits_.clear();
    for (const auto &[view, projection] : window_projections_) {
        if (view->mapped && view->visible) {
            native_presentation_pending_.insert(view);
        }
    }
    window_projections_.clear();
    if (forget) {
        presented_dialogs_.clear();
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
                             config_.scanout == ScanoutPolicy::Auto;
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
    scene_->direct_scanout = window_projections_.empty() && dialog_exits_.empty() &&
                             config_.scanout == ScanoutPolicy::Auto;
}
} // namespace prism::wm
