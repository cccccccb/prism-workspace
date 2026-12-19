#include "counter.hpp"

#include <array>
#include <charconv>
#include <utility>

#define PRISM_COUNTER_SETTING_KEY "app.counter_starter.value"

namespace prism::counter_starter {

Counter::Counter(const PrismHostApiV1 *host)
    : writer_(host), services_(host), settings_svc_(services_)
{
    Publish();

    if (services_.Available()) {
        status_ = "Loading…";
        Publish();
        load_call_ = settings_svc_.Get(PRISM_COUNTER_SETTING_KEY, LoadReceiver{this});
    }
}

void Counter::LoadReceiver::operator()(
    prism::app::ServiceResult<prism::svc::SettingsGetReplyDto> res) const
{
    self->OnLoaded(std::move(res));
}

void Counter::SaveReceiver::operator()(
    prism::app::ServiceResult<prism::svc::SettingsGetReplyDto> res) const
{
    self->OnSaved(std::move(res));
}

void Counter::OnTypedAction(std::uint32_t action_id, std::span<const PrismValueV1> args)
{
    static constexpr std::array<std::pair<LocalAction, ActionHandler>, 3> kHandlers = {{
        {LocalAction::Decrement, &Counter::HandleDecrement},
        {LocalAction::Increment, &Counter::HandleIncrement},
        {LocalAction::Reset, &Counter::HandleReset},
    }};

    const auto action = static_cast<LocalAction>(action_id);
    for (const auto &[key, handler] : kHandlers) {
        if (key == action) {
            (this->*handler)(args);
            return;
        }
    }
}

void Counter::OnServiceReply(const PrismServiceReplyV1 &reply)
{
    services_.OnServiceReply(reply);
}

void Counter::OnServiceEvent(const PrismServiceEventV1 &event)
{
    services_.OnServiceEvent(event);
}

void Counter::HandleDecrement(std::span<const PrismValueV1>)
{
    --count_;
    SaveAndPublish();
}

void Counter::HandleIncrement(std::span<const PrismValueV1>)
{
    ++count_;
    SaveAndPublish();
}

void Counter::HandleReset(std::span<const PrismValueV1>)
{
    count_ = 0;
    SaveAndPublish();
}

void Counter::OnLoaded(prism::app::ServiceResult<prism::svc::SettingsGetReplyDto> res)
{
    if (res.Ok() && res.value.found) {
        std::int64_t parsed = 0;
        const auto &raw = res.value.entry.value_json;
        const auto [end, ec] = std::from_chars(raw.data(), raw.data() + raw.size(), parsed);
        if (ec == std::errc{} && end == raw.data() + raw.size()) {
            count_ = parsed;
        }
    }

    status_ = res.Ok() ? "Synced" : "Offline";
    Publish();
}

void Counter::OnSaved(prism::app::ServiceResult<prism::svc::SettingsGetReplyDto> res)
{
    status_ = res.Ok() ? "Saved" : "Save failed";
    Publish();
}

void Counter::SaveAndPublish()
{
    if (services_.Available()) {
        status_ = "Saving…";
        save_call_ = settings_svc_.Set(PRISM_COUNTER_SETTING_KEY, std::to_string(count_),
                                       SaveReceiver{this});
    } else {
        status_ = "Local only";
    }

    Publish();
}

void Counter::Publish()
{
    const auto batch = writer_.Batch();
    writer_.SetValue(static_cast<double>(count_));
    writer_.SetStatus(status_);
}

} // namespace prism::counter_starter
