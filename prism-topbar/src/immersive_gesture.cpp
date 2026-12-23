#include "immersive_gesture.hpp"

#include <cmath>
#include <cstddef>
#include <string_view>

namespace prism::topbar {

namespace {

constexpr std::string_view kGroupGestureAction = "group:toggle-immersive";
constexpr double kGroupCommitDistance = 24.0;

bool SupportsLayoutControl(const PrismHostApiV1 *host) noexcept
{
    return host &&
           host->struct_size >=
               offsetof(PrismHostApiV1, control_gesture) + sizeof(host->control_gesture) &&
           host->control_gesture;
}

bool SameTarget(const PrismLayoutTargetV1 &a, const PrismLayoutTargetV1 &b) noexcept
{
    return a.wm_session == b.wm_session && a.output == b.output && a.workspace == b.workspace &&
           a.root == b.root && a.topology_revision == b.topology_revision &&
           a.layout_revision == b.layout_revision;
}

} // namespace

ImmersiveGestureController::ImmersiveGestureController(const PrismHostApiV1 *host) noexcept
    : host_(host)
{
}

void ImmersiveGestureController::ResetTarget() noexcept
{
    Cancel();
    target_ = {};
    revision_ = 0;
}

void ImmersiveGestureController::UpdateTarget(const PrismLayoutStateV1 &state)
{
    const PrismLayoutWorkspaceV1 *active = nullptr;
    for (std::size_t i = 0; i < state.workspaces_size; ++i) {
        const auto &workspace = state.workspaces[i];
        if (!workspace.active) {
            continue;
        }
        if (active) {
            Cancel();
            target_ = {};
            return;
        }
        active = &workspace;
    }

    PrismLayoutTargetV1 next{};
    if (active && active->root &&
        (active->mode == PRISM_LAYOUT_GROUP_NORMAL_V1 ||
         active->mode == PRISM_LAYOUT_GROUP_IMMERSIVE_V1)) {
        for (std::size_t i = 0; i < state.outputs_size; ++i) {
            const auto &output = state.outputs[i];
            if (output.id == active->output && output.supported) {
                next = {state.wm_session,     output.id, active->id,
                        active->root,         0,         state.topology_revision,
                        state.layout_revision};
                break;
            }
        }
    }

    if (active_gesture_ && !gesture_ended_ &&
        (!SameTarget(gesture_target_, next) || !active || active->mode != gesture_mode_)) {
        Cancel();
    }

    target_ = next;
    revision_ = state.revision;
    if (target_.wm_session && active) {
        mode_ = active->mode;
    }
}

void ImmersiveGestureController::HandleGesture(const PrismGestureEventV1 &event)
{
    if (event.struct_size < sizeof(event) || event.touch || !event.action ||
        !SupportsLayoutControl(host_)) {
        return;
    }

    const std::string_view action(event.action, event.action_size);
    if (action != kGroupGestureAction) {
        return;
    }

    PrismLayoutCommandV1 command{};
    command.struct_size = sizeof(command);
    command.gesture_id = event.gesture_id;
    command.phase = event.phase;
    command.operation = PRISM_LAYOUT_GROUP_GESTURE_V1;

    if (event.phase == PRISM_GESTURE_BEGIN_V1) {
        if (!target_.wm_session || active_gesture_) {
            return;
        }
        command.target = target_;
        if (host_->control_gesture(host_->context, &command) == 0) {
            active_gesture_ = event.gesture_id;
            gesture_target_ = target_;
            gesture_mode_ = mode_;
            gesture_ended_ = false;
        }
        return;
    }

    if (event.gesture_id != active_gesture_) {
        return;
    }

    if (event.phase == PRISM_GESTURE_END_V1) {
        const double dx = event.position.x - event.start.x;
        const double dy = event.position.y - event.start.y;
        if (std::isfinite(dx) && std::isfinite(dy) && dy >= kGroupCommitDistance &&
            dy >= std::abs(dx)) {
            command.intent = gesture_mode_ == PRISM_LAYOUT_GROUP_IMMERSIVE_V1
                                 ? PRISM_LAYOUT_EXIT_IMMERSIVE_V1
                                 : PRISM_LAYOUT_ENTER_IMMERSIVE_V1;
        }
        gesture_ended_ = true;
        if (host_->control_gesture(host_->context, &command) != 0) {
            ClearActiveGesture();
        }
    } else if (event.phase == PRISM_GESTURE_CANCEL_V1) {
        ClearActiveGesture();
    }
}

void ImmersiveGestureController::HandleControlResult(
    const PrismLayoutControlResultV1 &result) noexcept
{
    if (result.struct_size < sizeof(result) || result.gesture_id != active_gesture_) {
        return;
    }

    if (result.status == PRISM_LAYOUT_ENDED_V1 || result.status == PRISM_LAYOUT_CANCELLED_V1 ||
        result.status == PRISM_LAYOUT_REJECTED_V1) {
        ClearActiveGesture();
    }
}

void ImmersiveGestureController::Cancel() noexcept
{
    if (active_gesture_ && !gesture_ended_ && SupportsLayoutControl(host_)) {
        PrismLayoutCommandV1 command{};
        command.struct_size = sizeof(command);
        command.gesture_id = active_gesture_;
        command.phase = PRISM_GESTURE_CANCEL_V1;
        host_->control_gesture(host_->context, &command);
    }
    ClearActiveGesture();
}

void ImmersiveGestureController::ClearActiveGesture() noexcept
{
    active_gesture_ = 0;
    gesture_target_ = {};
    gesture_ended_ = false;
}

} // namespace prism::topbar
