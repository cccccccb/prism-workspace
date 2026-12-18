#include "dock_contract.hpp"

#include "prism/app/backend_sdk.hpp"
#include "prism/app/module_adapter.hpp"
#include "prism/contracts/launch.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>

namespace prism::dock {

namespace {

#define PRISM_DOCK_APP_PLAYER "demo_player"
#define PRISM_DOCK_APP_SETTINGS "demo_settings"
#define PRISM_DOCK_APP_NOTEPAD "prism_notepad"
#define PRISM_DOCK_ICON_REFRESH "refresh"
#define PRISM_DOCK_ICON_CHECK "check"
#define PRISM_DOCK_ICON_ERROR "error"

enum class Feedback { None, Pending, Complete, Failed };

struct RequestState {
    std::uint64_t id{0};
    bool presented{false};
    bool ready{false};
    Feedback feedback{Feedback::None};
};

static std::string_view FeedbackIcon(Feedback fb) noexcept
{
    if (fb == Feedback::Failed) {
        return PRISM_DOCK_ICON_ERROR;
    }

    if (fb == Feedback::Complete) {
        return PRISM_DOCK_ICON_CHECK;
    }

    return PRISM_DOCK_ICON_REFRESH;
}

} // namespace

class DockModule {
public:
    explicit DockModule(const PrismHostApiV1 *host) : host_(host), writer_(host), services_(host)
    {
        if (host_ &&
            host_->struct_size >= offsetof(PrismHostApiV1, subscribe_instances) +
                                      sizeof(host_->subscribe_instances) &&
            host_->subscribe_instances) {
            host_->subscribe_instances(host_->context);
        }

        Publish();
    }

    void OnTypedAction(std::uint32_t action_id, std::span<const PrismValueV1> args)
    {
        if (static_cast<LocalAction>(action_id) != LocalAction::LaunchApp) {
            return;
        }

        LaunchAppPayload payload{};
        if (!Contract::Decoder::DecodeLaunchApp(args, payload)) {
            return;
        }

        LaunchById(payload.app_id);
    }

    void InstanceEvent(const PrismInstanceEventV1 &event)
    {
        if (event.change == 0) {
            windows_.clear();
        } else if (event.change == 1) {
            windows_[event.instance_id] = std::string(event.app_id.data, event.app_id.size);
        } else if (event.change == 2) {
            windows_.erase(event.instance_id);
        }

        Publish();
    }

    void LaunchEvent(const PrismLaunchEventV1 &event)
    {
        if (!event.request_id) {
            return;
        }

        const std::string_view app(event.app_id.data, event.app_id.size);
        RequestState *state = FindRequestState(app);
        if (!state || event.request_id != state->id) {
            return;
        }

        using prism::contracts::LaunchMilestone;
        const auto milestone = static_cast<LaunchMilestone>(event.milestone);
        if (event.error_code || milestone == LaunchMilestone::Failed) {
            state->feedback = Feedback::Failed;
        } else if (milestone == LaunchMilestone::Exited) {
            state->feedback = Feedback::None;
        } else {
            if (milestone == LaunchMilestone::FirstPresented) {
                state->presented = true;
            }

            if (milestone == LaunchMilestone::BackendReady) {
                state->ready = true;
            }

            if (milestone == LaunchMilestone::Activated || (state->presented && state->ready)) {
                state->feedback = Feedback::Complete;
            }
        }

        Publish();
    }

    void OnServiceReply(const PrismServiceReplyV1 &reply)
    {
        services_.OnServiceReply(reply);
    }

    void OnServiceEvent(const PrismServiceEventV1 &event)
    {
        services_.OnServiceEvent(event);
    }

private:
    RequestState *FindRequestState(std::string_view app_id) noexcept
    {
        if (app_id == PRISM_DOCK_APP_PLAYER) {
            return &music_;
        }

        if (app_id == PRISM_DOCK_APP_SETTINGS) {
            return &settings_;
        }

        if (app_id == PRISM_DOCK_APP_NOTEPAD) {
            return &notepad_;
        }

        return nullptr;
    }

    void LaunchById(std::string_view app_id)
    {
        RequestState *state = FindRequestState(app_id);
        if (!state || !host_ || !host_->launch_app) {
            return;
        }

        *state = {};
        state->id = host_->launch_app(host_->context, {app_id.data(), app_id.size()});
        state->feedback = state->id ? Feedback::Pending : Feedback::Failed;
        Publish();
    }

    void Publish()
    {
        bool music_running = false;
        bool settings_running = false;
        bool notepad_running = false;
        for (const auto &[id, app] : windows_) {
            (void)id;
            music_running = music_running || (app == PRISM_DOCK_APP_PLAYER);
            settings_running = settings_running || (app == PRISM_DOCK_APP_SETTINGS);
            notepad_running = notepad_running || (app == PRISM_DOCK_APP_NOTEPAD);
        }

        const auto batch = writer_.Batch();
        writer_.SetMusicVisible(music_running);
        writer_.SetSettingsVisible(settings_running);
        writer_.SetNotepadVisible(notepad_running);
        writer_.SetRunningVisible(music_running || settings_running || notepad_running);
        writer_.SetMusicFeedbackIcon(FeedbackIcon(music_.feedback));
        writer_.SetMusicFeedbackVisible(music_.feedback != Feedback::None);
        writer_.SetSettingsFeedbackIcon(FeedbackIcon(settings_.feedback));
        writer_.SetSettingsFeedbackVisible(settings_.feedback != Feedback::None);
        writer_.SetNotepadFeedbackIcon(FeedbackIcon(notepad_.feedback));
        writer_.SetNotepadFeedbackVisible(notepad_.feedback != Feedback::None);
    }

    const PrismHostApiV1 *host_{nullptr};
    Contract::Writer writer_;
    prism::app::ServiceClient services_;
    std::map<std::uint64_t, std::string> windows_;
    RequestState music_;
    RequestState settings_;
    RequestState notepad_;
};

} // namespace prism::dock

PRISM_REGISTER_MODULE(prism::dock::DockModule, prism::dock::Contract)
