#include "topbar_contract.hpp"

#include "prism/app/backend_sdk.hpp"
#include "prism/app/module_adapter.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

namespace prism::topbar {

namespace {

#define PRISM_TOPBAR_GROUP_GESTURE "group:toggle-immersive"
#define PRISM_TOPBAR_SYS_NET_DIR "/sys/class/net"
#define PRISM_TOPBAR_SYS_POWER_DIR "/sys/class/power_supply"
#define PRISM_TOPBAR_ICON_WIFI "wifi"
#define PRISM_TOPBAR_ICON_WIFI_OFF "wifi-off"
#define PRISM_TOPBAR_ICON_POWER "power"
#define PRISM_TOPBAR_ICON_BATTERY "battery"

constexpr double kGroupCommitDistance = 24.0;

static bool SupportsLayout(const PrismHostApiV1 *host) noexcept
{
    return host &&
           host->struct_size >=
               offsetof(PrismHostApiV1, control_gesture) + sizeof(host->control_gesture) &&
           host->subscribe_layout && host->control_gesture;
}

static bool SameTarget(const PrismLayoutTargetV1 &first, const PrismLayoutTargetV1 &second) noexcept
{
    return first.wm_session == second.wm_session && first.output == second.output &&
           first.workspace == second.workspace && first.root == second.root &&
           first.topology_revision == second.topology_revision &&
           first.layout_revision == second.layout_revision;
}

static std::string DetectNetworkIcon()
{
    std::error_code error;
    for (const auto &item : std::filesystem::directory_iterator(PRISM_TOPBAR_SYS_NET_DIR, error)) {
        if (item.path().filename() == "lo") {
            continue;
        }

        std::string state;
        std::ifstream(item.path() / "operstate") >> state;
        if (state == "up") {
            return PRISM_TOPBAR_ICON_WIFI;
        }
    }

    return PRISM_TOPBAR_ICON_WIFI_OFF;
}

static std::string DetectPowerIcon()
{
    std::error_code error;
    for (const auto &item :
         std::filesystem::directory_iterator(PRISM_TOPBAR_SYS_POWER_DIR, error)) {
        std::string type;
        std::ifstream(item.path() / "type") >> type;
        if (type == "Battery") {
            return PRISM_TOPBAR_ICON_BATTERY;
        }
    }

    return PRISM_TOPBAR_ICON_POWER;
}

} // namespace

class TopbarModule {
public:
    explicit TopbarModule(const PrismHostApiV1 *host)
        : host_(host), writer_(host), services_(host), system_(services_)
    {
        if (SupportsLayout(host_)) {
            subscription_ = host_->subscribe_layout(host_->context, 1);
        }

        UpdateStatus();
    }

    void Tick(std::uint64_t)
    {
        UpdateStatus();
    }

    void OnServiceReply(const PrismServiceReplyV1 &reply)
    {
        services_.OnServiceReply(reply);
    }

    void OnServiceEvent(const PrismServiceEventV1 &event)
    {
        services_.OnServiceEvent(event);
    }

    void LayoutState(const PrismLayoutStateV1 &state)
    {
        if (state.struct_size < sizeof(state) || state.subscription_id != subscription_) {
            return;
        }

        if (state.status != 0) {
            CancelGesture();
            target_ = {};
            revision_ = 0;
            return;
        }

        if (state.wm_session == target_.wm_session && state.revision <= revision_) {
            return;
        }

        const PrismLayoutWorkspaceV1 *active = nullptr;
        for (std::size_t i = 0; i < state.workspaces_size; ++i) {
            const auto &workspace = state.workspaces[i];
            if (!workspace.active) {
                continue;
            }

            if (active) {
                CancelGesture();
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
            CancelGesture();
        }

        target_ = next;
        revision_ = state.revision;
        if (target_.wm_session) {
            mode_ = active->mode;
            const auto batch = writer_.Batch();
            writer_.SetGroupImmersiveOpacity(mode_ == PRISM_LAYOUT_GROUP_IMMERSIVE_V1 ? 1.0 : 0.0);
        }
    }

    void Gesture(const PrismGestureEventV1 &event)
    {
        if (event.struct_size < sizeof(event) || event.touch || !event.action) {
            return;
        }

        if (std::string_view(event.action, event.action_size) != PRISM_TOPBAR_GROUP_GESTURE) {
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

    void UpdateStatus()
    {
        const std::time_t now = std::time(nullptr);
        std::tm local{};
        ::localtime_r(&now, &local);
        char clock_buf[64]{};
        std::strftime(clock_buf, sizeof(clock_buf), "%b-%d %H:%M:%S", &local);

        const std::string network_icon = DetectNetworkIcon();
        const std::string power_icon = DetectPowerIcon();

        {
            const auto batch = writer_.Batch();
            writer_.SetClockTime(clock_buf);
            writer_.SetNetworkIcon(network_icon);
            writer_.SetPowerIcon(power_icon);
        }

        prism::app::Tick(host_);
    }

    const PrismHostApiV1 *host_{nullptr};
    Contract::Writer writer_;
    prism::app::ServiceClient services_;
    prism::app::SystemClient system_;
    std::uint64_t subscription_{0};
    std::uint64_t revision_{0};
    PrismLayoutTargetV1 target_{};
    std::uint32_t mode_{PRISM_LAYOUT_GROUP_NORMAL_V1};
    std::uint64_t active_gesture_{0};
    PrismLayoutTargetV1 gesture_target_{};
    std::uint32_t gesture_mode_{PRISM_LAYOUT_GROUP_NORMAL_V1};
    bool gesture_ended_{false};
};

} // namespace prism::topbar

PRISM_REGISTER_MODULE(prism::topbar::TopbarModule, prism::topbar::Contract)
