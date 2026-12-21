#include "counter.hpp"

#include <array>
#include <charconv>
#include <utility>

#define PRISM_COUNTER_SETTING_KEY "app.counter_starter.value"

namespace prism::counter_starter {

Counter::Counter(const PrismHostApiV1 *host) : writer_(host), bus_(host)
{
    Publish();

    if (bus_.Available()) {
        status_ = "Loading…";
        Publish();
        load_call_ = bus_.Send(prism::proto::settings::Get{.key = PRISM_COUNTER_SETTING_KEY},
                               LoadReceiver{this});
    }
}

void Counter::LoadReceiver::operator()(
    prism::app::ServiceResult<prism::proto::settings::GetReply> res) const
{
    self->OnLoaded(std::move(res));
}

void Counter::SaveReceiver::operator()(
    prism::app::ServiceResult<prism::proto::settings::GetReply> res) const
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
    bus_.OnServiceReply(reply);
}

void Counter::OnServiceEvent(const PrismServiceEventV1 &event)
{
    bus_.OnServiceEvent(event);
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

void Counter::OnLoaded(prism::app::ServiceResult<prism::proto::settings::GetReply> res)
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

void Counter::OnSaved(prism::app::ServiceResult<prism::proto::settings::GetReply> res)
{
    status_ = res.Ok() ? "Saved" : "Save failed";
    Publish();
}

void Counter::SaveAndPublish()
{
    if (bus_.Available()) {
        status_ = "Saving…";
        save_call_ = bus_.Send(prism::proto::settings::Set{.key = PRISM_COUNTER_SETTING_KEY,
                                                           .value_json = std::to_string(count_)},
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
