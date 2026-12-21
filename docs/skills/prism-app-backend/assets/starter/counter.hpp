#pragma once

#include "counter_contract.hpp"

#include "prism/app/message_bus.hpp"
#include "prism/protocols/settings.hpp"

#include <cstdint>
#include <span>
#include <string>

namespace prism::counter_starter {

class Counter {
public:
    explicit Counter(const PrismHostApiV1 *host);

    void OnTypedAction(std::uint32_t action_id, std::span<const PrismValueV1> args);
    void OnServiceReply(const PrismServiceReplyV1 &reply);
    void OnServiceEvent(const PrismServiceEventV1 &event);

private:
    using ActionHandler = void (Counter::*)(std::span<const PrismValueV1>);

    struct LoadReceiver {
        Counter *self;

        void operator()(prism::app::ServiceResult<prism::proto::settings::GetReply> res) const;
    };

    struct SaveReceiver {
        Counter *self;

        void operator()(prism::app::ServiceResult<prism::proto::settings::GetReply> res) const;
    };

    void HandleDecrement(std::span<const PrismValueV1>);
    void HandleIncrement(std::span<const PrismValueV1>);
    void HandleReset(std::span<const PrismValueV1>);

    void OnLoaded(prism::app::ServiceResult<prism::proto::settings::GetReply> res);
    void OnSaved(prism::app::ServiceResult<prism::proto::settings::GetReply> res);
    void SaveAndPublish();
    void Publish();

    Contract::Writer writer_;
    prism::app::MessageBus bus_;
    prism::app::CallGuard load_call_;
    prism::app::CallGuard save_call_;
    std::int64_t count_{0};
    std::string status_{"Ready"};
};

} // namespace prism::counter_starter
