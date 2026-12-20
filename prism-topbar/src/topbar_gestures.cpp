#include "topbar_gestures.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <string_view>

namespace prism::topbar {

namespace {

constexpr std::string_view kGroupGestureAction = "group:toggle-immersive";
constexpr std::string_view kTileDragGestureAction = "blueprint:drag-tile";
constexpr std::string_view kSeamDragGestureAction = "blueprint:drag-seam";

constexpr double kGroupCommitDistance = 24.0;
constexpr std::uint64_t kSeamThrottleNs = 32000000ULL;
constexpr double kBlueprintCanvasOriginX = 14.0;
constexpr double kBlueprintCanvasOriginY = 61.0;

enum class TopbarGestureKind : std::uint8_t {
    Unknown = 0,
    GroupImmersive,
    BlueprintTileDrag,
    BlueprintSeamDrag,
};

struct GestureKindEntry {
    std::string_view token;
    TopbarGestureKind kind;
};

constexpr std::array<GestureKindEntry, 3> kGestureKinds = {{
    {kGroupGestureAction, TopbarGestureKind::GroupImmersive},
    {kTileDragGestureAction, TopbarGestureKind::BlueprintTileDrag},
    {kSeamDragGestureAction, TopbarGestureKind::BlueprintSeamDrag},
}};

TopbarGestureKind ParseGestureKind(std::string_view action) noexcept
{
    for (const auto &entry : kGestureKinds) {
        if (entry.token == action) {
            return entry.kind;
        }
    }
    return TopbarGestureKind::Unknown;
}

bool SupportsLayoutControl(const PrismHostApiV1 *host) noexcept
{
    return host &&
           host->struct_size >=
               offsetof(PrismHostApiV1, control_gesture) + sizeof(host->control_gesture) &&
           host->control_gesture;
}

bool SameTarget(const PrismLayoutTargetV1 &first, const PrismLayoutTargetV1 &second) noexcept
{
    return first.wm_session == second.wm_session && first.output == second.output &&
           first.workspace == second.workspace && first.root == second.root &&
           first.topology_revision == second.topology_revision &&
           first.layout_revision == second.layout_revision;
}

} // namespace

TopbarGestureController::TopbarGestureController(const PrismHostApiV1 *host, const WmBridge &wm,
                                                 const BlueprintModel &blueprint) noexcept
    : host_(host), wm_(wm), blueprint_(blueprint)
{
}

void TopbarGestureController::ResetTarget() noexcept
{
    CancelGroupGesture();
    target_ = {};
    revision_ = 0;
}

void TopbarGestureController::UpdateGroupTarget(const PrismLayoutStateV1 &state)
{
    const PrismLayoutWorkspaceV1 *active = nullptr;
    for (std::size_t i = 0; i < state.workspaces_size; ++i) {
        const auto &workspace = state.workspaces[i];
        if (!workspace.active) {
            continue;
        }
        if (active) {
            CancelGroupGesture();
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
        CancelGroupGesture();
    }

    target_ = next;
    revision_ = state.revision;
    if (target_.wm_session && active) {
        mode_ = active->mode;
    }
}

void TopbarGestureController::HandleGesture(const PrismGestureEventV1 &event,
                                            std::uint64_t hovered_tile_id)
{
    if (event.struct_size < sizeof(event) || event.touch || !event.action) {
        return;
    }

    const std::string_view action(event.action, event.action_size);
    switch (ParseGestureKind(action)) {
    case TopbarGestureKind::GroupImmersive:
        HandleGroupGesture(event);
        break;
    case TopbarGestureKind::BlueprintTileDrag:
        HandleTileDragGesture(event, hovered_tile_id);
        break;
    case TopbarGestureKind::BlueprintSeamDrag:
        HandleSeamDragGesture(event);
        break;
    case TopbarGestureKind::Unknown:
        break;
    }
}

void TopbarGestureController::HandleControlResult(const PrismLayoutControlResultV1 &result) noexcept
{
    if (result.struct_size < sizeof(result) || result.gesture_id != active_gesture_) {
        return;
    }

    if (result.status == PRISM_LAYOUT_ENDED_V1 || result.status == PRISM_LAYOUT_CANCELLED_V1 ||
        result.status == PRISM_LAYOUT_REJECTED_V1) {
        ClearGroupGesture();
    }
}

void TopbarGestureController::CancelGroupGesture() noexcept
{
    if (active_gesture_ && !gesture_ended_ && SupportsLayoutControl(host_)) {
        PrismLayoutCommandV1 command{};
        command.struct_size = sizeof(command);
        command.gesture_id = active_gesture_;
        command.phase = PRISM_GESTURE_CANCEL_V1;
        host_->control_gesture(host_->context, &command);
    }
    ClearGroupGesture();
}

void TopbarGestureController::ClearGroupGesture() noexcept
{
    active_gesture_ = 0;
    gesture_target_ = {};
    gesture_ended_ = false;
}

void TopbarGestureController::HandleGroupGesture(const PrismGestureEventV1 &event)
{
    if (!SupportsLayoutControl(host_)) {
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
            ClearGroupGesture();
        }
    } else if (event.phase == PRISM_GESTURE_CANCEL_V1) {
        ClearGroupGesture();
    }
}

void TopbarGestureController::HandleTileDragGesture(const PrismGestureEventV1 &event,
                                                    std::uint64_t hovered_tile_id)
{
    if (event.phase == PRISM_GESTURE_BEGIN_V1) {
        const ProjectedTile *start_tile = nullptr;
        for (const auto &tile : blueprint_.Tiles()) {
            if (tile.node_id == hovered_tile_id) {
                start_tile = &tile;
                break;
            }
        }
        if (!start_tile) {
            start_tile = blueprint_.FindTileAtCanvas(event.start.x - kBlueprintCanvasOriginX,
                                                     event.start.y - kBlueprintCanvasOriginY);
        }
        if (!start_tile) {
            return;
        }

        drag_tile_gesture_ = event.gesture_id;
        drag_source_node_id_ = start_tile->node_id;
        drag_origin_canvas_x_ = start_tile->pos_x + start_tile->tile_w * 0.5;
        drag_origin_canvas_y_ = start_tile->pos_y + start_tile->tile_h * 0.5;
        drag_target_node_id_ = 0;
        wm_.HighlightBlueprint(drag_source_node_id_, true);
        return;
    }

    if (event.gesture_id != drag_tile_gesture_) {
        return;
    }

    const double cur_x = drag_origin_canvas_x_ + (event.position.x - event.start.x);
    const double cur_y = drag_origin_canvas_y_ + (event.position.y - event.start.y);
    const ProjectedTile *target = blueprint_.FindTileAtCanvas(cur_x, cur_y);

    if (event.phase == PRISM_GESTURE_UPDATE_V1) {
        const std::uint64_t next_target =
            (target && target->node_id != drag_source_node_id_) ? target->node_id : 0;
        if (next_target != drag_target_node_id_) {
            drag_target_node_id_ = next_target;
            wm_.HighlightBlueprint(next_target ? next_target : drag_source_node_id_, true);
        }
        return;
    }

    if (event.phase == PRISM_GESTURE_END_V1 && target && target->node_id != drag_source_node_id_) {
        const BlueprintDropZone zone = BlueprintModel::DropZoneForPoint(*target, cur_x, cur_y);
        wm_.MoveNode(drag_source_node_id_, target->node_id, zone);
    }

    drag_tile_gesture_ = 0;
    drag_source_node_id_ = 0;
    drag_target_node_id_ = 0;
    wm_.ClearBlueprintHighlight(true);
    wm_.ClearBlueprintHighlight(false);
}

void TopbarGestureController::HandleSeamDragGesture(const PrismGestureEventV1 &event)
{
    if (event.phase == PRISM_GESTURE_BEGIN_V1) {
        const ProjectedSeam *seam = blueprint_.FindSeamAtCanvas(
            event.start.x - kBlueprintCanvasOriginX, event.start.y - kBlueprintCanvasOriginY);
        if (!seam && !blueprint_.Seams().empty()) {
            seam = &blueprint_.Seams().front();
        }
        if (!seam) {
            return;
        }
        drag_seam_gesture_ = event.gesture_id;
        drag_seam_ = *seam;
        drag_origin_canvas_x_ = seam->pos_x + seam->seam_w * 0.5;
        drag_origin_canvas_y_ = seam->pos_y + seam->seam_h * 0.5;
        last_seam_send_ns_ = 0;
        return;
    }

    if (event.gesture_id != drag_seam_gesture_) {
        return;
    }

    const double cur_x = drag_origin_canvas_x_ + (event.position.x - event.start.x);
    const double cur_y = drag_origin_canvas_y_ + (event.position.y - event.start.y);
    const double ratio = BlueprintModel::SeamRatioForPoint(drag_seam_, cur_x, cur_y);

    if (event.phase == PRISM_GESTURE_UPDATE_V1) {
        if (event.monotonic_ns >= last_seam_send_ns_ + kSeamThrottleNs) {
            last_seam_send_ns_ = event.monotonic_ns;
            wm_.SetBoundaryRatio(drag_seam_.seam_id, ratio);
        }
        return;
    }

    if (event.phase == PRISM_GESTURE_END_V1) {
        wm_.SetBoundaryRatio(drag_seam_.seam_id, ratio);
    }
    drag_seam_gesture_ = 0;
}

} // namespace prism::topbar
