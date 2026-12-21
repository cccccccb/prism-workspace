#include "prism/app/message_bus.hpp"

#include <array>

namespace prism::app {

namespace {

static bool HasStateBatchApi(const PrismHostApiV1 *host) noexcept
{
    return host &&
           host->struct_size >=
               offsetof(PrismHostApiV1, commit_state_batch) + sizeof(host->commit_state_batch) &&
           host->begin_state_batch && host->commit_state_batch;
}

static bool HasServiceBusApi(const PrismHostApiV1 *host) noexcept
{
    return host &&
           host->struct_size >=
               offsetof(PrismHostApiV1, unsubscribe_service) + sizeof(host->unsubscribe_service) &&
           host->invoke_service && host->cancel_service_call && host->subscribe_service &&
           host->unsubscribe_service;
}

} // namespace

StateBatchGuard::StateBatchGuard(const PrismHostApiV1 *host) noexcept : host_(host)
{
    if (HasStateBatchApi(host_)) {
        active_ = (host_->begin_state_batch(host_->context) == 0);
    }
}

StateBatchGuard::~StateBatchGuard() noexcept
{
    if (active_ && HasStateBatchApi(host_)) {
        host_->commit_state_batch(host_->context);
    }
}

CallGuard::CallGuard(MessageBus *bus, std::uint64_t req_id) noexcept : bus_(bus), req_id_(req_id)
{
}

CallGuard::~CallGuard() noexcept
{
    Cancel();
}

CallGuard::CallGuard(CallGuard &&other) noexcept : bus_(other.bus_), req_id_(other.req_id_)
{
    other.bus_ = nullptr;
    other.req_id_ = 0;
}

CallGuard &CallGuard::operator=(CallGuard &&other) noexcept
{
    if (this != &other) {
        Cancel();
        bus_ = other.bus_;
        req_id_ = other.req_id_;
        other.bus_ = nullptr;
        other.req_id_ = 0;
    }
    return *this;
}

void CallGuard::Cancel() noexcept
{
    if (bus_ && req_id_ != 0) {
        bus_->CancelCall(req_id_);
    }
    bus_ = nullptr;
    req_id_ = 0;
}

ScopedSubscription::ScopedSubscription(MessageBus *bus, std::uint64_t sub_id) noexcept
    : bus_(bus), sub_id_(sub_id)
{
}

ScopedSubscription::~ScopedSubscription() noexcept
{
    Unsubscribe();
}

ScopedSubscription::ScopedSubscription(ScopedSubscription &&other) noexcept
    : bus_(other.bus_), sub_id_(other.sub_id_)
{
    other.bus_ = nullptr;
    other.sub_id_ = 0;
}

ScopedSubscription &ScopedSubscription::operator=(ScopedSubscription &&other) noexcept
{
    if (this != &other) {
        Unsubscribe();
        bus_ = other.bus_;
        sub_id_ = other.sub_id_;
        other.bus_ = nullptr;
        other.sub_id_ = 0;
    }
    return *this;
}

void ScopedSubscription::Unsubscribe() noexcept
{
    if (bus_ && sub_id_ != 0) {
        bus_->Unsubscribe(sub_id_);
    }
    bus_ = nullptr;
    sub_id_ = 0;
}

MessageBus::MessageBus(const PrismHostApiV1 *host) noexcept : host_(host)
{
}

MessageBus::~MessageBus() noexcept
{
    CancelAll();
}

bool MessageBus::Available() const noexcept
{
    return HasServiceBusApi(host_);
}

std::string MessageBus::ExportParentWindow() const
{
    if (!host_ ||
        host_->struct_size <
            offsetof(PrismHostApiV1, export_parent_window) + sizeof(host_->export_parent_window) ||
        !host_->export_parent_window) {
        return {};
    }

    std::array<char, 256> buffer{};
    const std::size_t len =
        host_->export_parent_window(host_->context, buffer.data(), buffer.size());
    if (len == 0U || len >= buffer.size()) {
        return {};
    }
    return std::string(buffer.data(), len);
}

std::uint64_t MessageBus::InvokeRaw(svc::ServiceId service, std::uint32_t method_id,
                                    std::span<const std::uint8_t> payload, RawReplyHandler on_reply,
                                    int attached_fd)
{
    if (!Available()) {
        return 0;
    }

    PrismServiceCallV1 call{};
    call.struct_size = sizeof(call);
    call.service_id = static_cast<std::uint32_t>(service);
    call.method_id = method_id;
    call.flags = PRISM_SVC_FLAG_JSON_DTO_V1;
    call.payload = {payload.data(), payload.size()};
    call.attached_fd = attached_fd;

    const std::uint64_t id = host_->invoke_service(host_->context, &call);
    if (id != 0 && on_reply) {
        pending_calls_[id] = std::move(on_reply);
    }

    return id;
}

void MessageBus::CancelCall(std::uint64_t req_id) noexcept
{
    if (req_id == 0) {
        return;
    }

    const auto it = pending_calls_.find(req_id);
    if (it != pending_calls_.end()) {
        pending_calls_.erase(it);
        if (Available()) {
            host_->cancel_service_call(host_->context, req_id);
        }
    }
}

std::uint64_t MessageBus::SubscribeRaw(svc::ServiceId service, std::uint32_t topic_id,
                                       std::span<const std::uint8_t> filter_payload,
                                       RawEventHandler on_event)
{
    if (!Available()) {
        return 0;
    }

    const PrismServiceBytesV1 filter{filter_payload.data(), filter_payload.size()};
    const std::uint64_t id = host_->subscribe_service(
        host_->context, static_cast<std::uint32_t>(service), topic_id, filter);
    if (id != 0 && on_event) {
        subscriptions_[id] = std::move(on_event);
    }

    return id;
}

void MessageBus::Unsubscribe(std::uint64_t sub_id) noexcept
{
    if (sub_id == 0) {
        return;
    }

    const auto it = subscriptions_.find(sub_id);
    if (it != subscriptions_.end()) {
        subscriptions_.erase(it);
        if (Available()) {
            host_->unsubscribe_service(host_->context, sub_id);
        }
    }
}

void MessageBus::CancelAll() noexcept
{
    if (Available()) {
        for (const auto &[req_id, handler] : pending_calls_) {
            (void)handler;
            host_->cancel_service_call(host_->context, req_id);
        }

        for (const auto &[sub_id, handler] : subscriptions_) {
            (void)handler;
            host_->unsubscribe_service(host_->context, sub_id);
        }
    }

    pending_calls_.clear();
    subscriptions_.clear();
}

void MessageBus::OnServiceReply(const PrismServiceReplyV1 &reply)
{
    const auto it = pending_calls_.find(reply.request_id);
    if (it == pending_calls_.end()) {
        return;
    }

    auto handler = std::move(it->second);
    if ((reply.flags & PRISM_SVC_FLAG_STREAM_MORE_V1) == 0u) {
        pending_calls_.erase(it);
    }

    if (handler) {
        handler(reply);
    }
}

void MessageBus::OnServiceEvent(const PrismServiceEventV1 &event)
{
    const auto it = subscriptions_.find(event.subscription_id);
    if (it == subscriptions_.end()) {
        return;
    }

    auto handler = it->second;
    if (handler) {
        handler(event);
    }
}

} // namespace prism::app
