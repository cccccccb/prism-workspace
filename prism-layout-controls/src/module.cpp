#include "layout_controls_contract.hpp"

#include "prism/app/module_adapter.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace prism::layout_controls {

namespace {

#define PRISM_LC_GESTURE_BOUNDARY "boundary:resize"
#define PRISM_LC_GESTURE_FULLSCREEN "window:fullscreen"
#define PRISM_LC_GESTURE_HORIZONTAL "window:horizontal"
#define PRISM_LC_GESTURE_VERTICAL "window:vertical"
#define PRISM_LC_ICON_FULLSCREEN "fullscreen"
#define PRISM_LC_ICON_RESTORE "restore"

static bool SupportsLayout(const PrismHostApiV1 *host) noexcept
{
    return host &&
           host->struct_size >=
               offsetof(PrismHostApiV1, control_gesture) + sizeof(host->control_gesture) &&
           host->subscribe_layout && host->control_gesture;
}

static bool SameIdentity(const PrismLayoutTargetV1 &first,
                         const PrismLayoutTargetV1 &second) noexcept
{
    return first.wm_session == second.wm_session && first.output == second.output &&
           first.workspace == second.workspace && first.root == second.root &&
           first.boundary == second.boundary && first.topology_revision == second.topology_revision;
}

static const PrismLayoutBoundaryV1 *SelectedBoundary(const PrismLayoutStateV1 &state) noexcept
{
    if (state.struct_size <
            offsetof(PrismLayoutStateV1, control_handle) + sizeof(state.control_handle) ||
        !state.control_handle ||
        state.control_handle->struct_size < offsetof(PrismLayoutControlHandleV1, node) ||
        !state.control_handle->visible || !state.control_handle->boundary) {
        return nullptr;
    }

    for (std::size_t i = 0; i < state.boundaries_size; ++i) {
        const auto &boundary = state.boundaries[i];
        if (boundary.id == state.control_handle->boundary && boundary.visible &&
            boundary.resizable && boundary.axis <= 1) {
            return &boundary;
        }
    }

    return nullptr;
}

static PrismLayoutTargetV1 FindTarget(const PrismLayoutStateV1 &state, std::uint64_t workspace_id,
                                      std::uint64_t boundary_id) noexcept
{
    if (!workspace_id) {
        return {};
    }

    for (std::size_t i = 0; i < state.workspaces_size; ++i) {
        const auto &workspace = state.workspaces[i];
        if (workspace.id != workspace_id || !workspace.active || !workspace.root) {
            continue;
        }

        for (std::size_t j = 0; j < state.outputs_size; ++j) {
            const auto &output = state.outputs[j];
            if (output.id == workspace.output && output.supported) {
                return {state.wm_session,     output.id,    workspace.id,
                        workspace.root,       boundary_id, state.topology_revision,
                        state.layout_revision};
            }
        }
    }

    return {};
}

} // namespace

class LayoutControlsModule {
public:
    explicit LayoutControlsModule(const PrismHostApiV1 *host) : host_(host), writer_(host)
    {
        {
            const auto batch = writer_.Batch();
            writer_.SetHandleVisible(false);
            writer_.SetHandleWidth(4.0);
            writer_.SetHandleHeight(32.0);
            writer_.SetWindowVisible(false);
            writer_.SetSplitEnabled(false);
            writer_.SetSplitOpacity(0.35);
            writer_.SetFullscreenIcon(PRISM_LC_ICON_FULLSCREEN);
        }

        if (SupportsLayout(host_)) {
            subscription_ = host_->subscribe_layout(host_->context, 1);
        }
    }

    void LayoutState(const PrismLayoutStateV1 &state)
    {
        constexpr auto required =
            offsetof(PrismLayoutStateV1, boundaries_size) + sizeof(state.boundaries_size);
        if (state.struct_size < required || !subscription_ ||
            state.subscription_id != subscription_) {
            return;
        }

        if (state.status != 0) {
            Hide();
            session_ = 0;
            revision_ = 0;
            return;
        }

        if (state.wm_session == session_ && state.revision <= revision_) {
            return;
        }

        const auto *boundary = SelectedBoundary(state);
        const PrismLayoutNodeV1 *selected = nullptr;
        if (state.struct_size >=
                offsetof(PrismLayoutStateV1, control_handle) + sizeof(state.control_handle) &&
            state.control_handle &&
            state.control_handle->struct_size >= sizeof(*state.control_handle) &&
            state.control_handle->visible && state.control_handle->node) {
            for (std::size_t i = 0; i < state.nodes_size; ++i) {
                if (state.nodes[i].id == state.control_handle->node && state.nodes[i].visible &&
                    state.nodes[i].kind == 1) {
                    selected = &state.nodes[i];
                    break;
                }
            }
        }

        const std::uint64_t ws_id = selected ? selected->workspace : (boundary ? boundary->workspace : 0);
        const auto next = FindTarget(state, ws_id, boundary ? boundary->id : 0);
        const std::uint64_t next_node = selected ? selected->id : 0;

        if (active_gesture_ && !gesture_ended_ &&
            (!SameIdentity(gesture_target_, next) || gesture_node_ != next_node)) {
            CancelGesture();
        }

        window_node_ = next_node;
        window_intent_ = (selected && selected->fullscreen) ? PRISM_LAYOUT_EXIT_WINDOW_FULLSCREEN_V1
                                                            : PRISM_LAYOUT_ENTER_WINDOW_FULLSCREEN_V1;
        bool split = false;
        if (selected && !selected->fullscreen) {
            for (std::size_t i = 0; i < state.nodes_size; ++i) {
                split = split ||
                        (state.nodes[i].id == selected->parent && state.nodes[i].children_size > 1);
            }
        }

        target_ = next;
        session_ = state.wm_session;
        revision_ = state.revision;

        const auto batch = writer_.Batch();
        writer_.SetWindowVisible(window_node_ != 0);
        writer_.SetSplitEnabled(split);
        writer_.SetSplitOpacity(split ? 1.0 : 0.35);
        writer_.SetFullscreenIcon((selected && selected->fullscreen) ? PRISM_LC_ICON_RESTORE
                                                                     : PRISM_LC_ICON_FULLSCREEN);
        if (target_.wm_session && boundary) {
            writer_.SetHandleWidth(boundary->axis == 0 ? 4.0 : 32.0);
            writer_.SetHandleHeight(boundary->axis == 0 ? 32.0 : 4.0);
        }
        writer_.SetHandleVisible(target_.wm_session != 0 && !window_node_);
    }

    void Gesture(const PrismGestureEventV1 &event)
    {
        if (event.struct_size < sizeof(event) || event.touch || !event.action) {
            return;
        }

        const std::string_view action(event.action, event.action_size);
        const bool is_window = action == PRISM_LC_GESTURE_FULLSCREEN ||
                               action == PRISM_LC_GESTURE_HORIZONTAL ||
                               action == PRISM_LC_GESTURE_VERTICAL;
        if (!is_window && action != PRISM_LC_GESTURE_BOUNDARY) {
            return;
        }

        PrismLayoutCommandV1 command{};
        command.struct_size = sizeof(command);
        command.gesture_id = event.gesture_id;
        command.phase = event.phase;
        command.operation =
            is_window ? PRISM_LAYOUT_WINDOW_GESTURE_V1 : PRISM_LAYOUT_BOUNDARY_GESTURE_V1;

        if (event.phase == PRISM_GESTURE_BEGIN_V1) {
            if (!target_.wm_session || active_gesture_ || is_window != (window_node_ != 0)) {
                return;
            }

            command.target = target_;
            command.node = window_node_;
            if (host_->control_gesture(host_->context, &command) == 0) {
                active_gesture_ = event.gesture_id;
                gesture_target_ = target_;
                gesture_node_ = window_node_;
                gesture_intent_ = action == PRISM_LC_GESTURE_HORIZONTAL
                                      ? PRISM_LAYOUT_SPLIT_HORIZONTAL_V1
                                  : action == PRISM_LC_GESTURE_VERTICAL
                                      ? PRISM_LAYOUT_SPLIT_VERTICAL_V1
                                      : window_intent_;
                button_x_ = action == PRISM_LC_GESTURE_HORIZONTAL ? 60.0
                            : action == PRISM_LC_GESTURE_VERTICAL ? 112.0
                                                                  : 8.0;
                gesture_ended_ = false;
            }
            return;
        }

        if (event.gesture_id != active_gesture_) {
            return;
        }

        if (event.phase == PRISM_GESTURE_END_V1) {
            if (is_window && (event.position.x < button_x_ || event.position.x >= button_x_ + 48.0 ||
                              event.position.y < 8.0 || event.position.y >= 48.0)) {
                command.phase = PRISM_GESTURE_CANCEL_V1;
            } else {
                command.intent = is_window ? gesture_intent_ : PRISM_LAYOUT_APPLY_BOUNDARY_V1;
            }

            gesture_ended_ = true;
            if (host_->control_gesture(host_->context, &command) != 0) {
                ClearGesture();
            }
        } else if (event.phase == PRISM_GESTURE_CANCEL_V1) {
            ClearGesture();
        }
    }

    void ControlResult(const PrismLayoutControlResultV1 &result)
    {
        if (result.struct_size < sizeof(result) || result.gesture_id != active_gesture_) {
            return;
        }

        if (result.status == PRISM_LAYOUT_ENDED_V1 || result.status == PRISM_LAYOUT_CANCELLED_V1 ||
            result.status == PRISM_LAYOUT_REJECTED_V1) {
            ClearGesture();
        }
    }

private:
    void ClearGesture() noexcept
    {
        active_gesture_ = 0;
        gesture_target_ = {};
        gesture_ended_ = false;
        gesture_node_ = 0;
        gesture_intent_ = PRISM_LAYOUT_INTENT_NONE_V1;
    }

    void CancelGesture() noexcept
    {
        if (active_gesture_ && !gesture_ended_ && SupportsLayout(host_)) {
            PrismLayoutCommandV1 command{};
            command.struct_size = sizeof(command);
            command.gesture_id = active_gesture_;
            command.phase = PRISM_GESTURE_CANCEL_V1;
            host_->control_gesture(host_->context, &command);
        }
        ClearGesture();
    }

    void Hide()
    {
        CancelGesture();
        target_ = {};
        window_node_ = 0;
        const auto batch = writer_.Batch();
        writer_.SetWindowVisible(false);
        writer_.SetHandleVisible(false);
    }

    const PrismHostApiV1 *host_{nullptr};
    Contract::Writer writer_;
    std::uint64_t subscription_{0};
    std::uint64_t session_{0};
    std::uint64_t revision_{0};
    PrismLayoutTargetV1 target_{};
    std::uint64_t active_gesture_{0};
    PrismLayoutTargetV1 gesture_target_{};
    bool gesture_ended_{false};
    std::uint64_t window_node_{0};
    std::uint64_t gesture_node_{0};
    PrismLayoutIntentV1 window_intent_{PRISM_LAYOUT_INTENT_NONE_V1};
    PrismLayoutIntentV1 gesture_intent_{PRISM_LAYOUT_INTENT_NONE_V1};
    double button_x_{0.0};
};

} // namespace prism::layout_controls

PRISM_REGISTER_MODULE(prism::layout_controls::LayoutControlsModule,
                      prism::layout_controls::Contract)
