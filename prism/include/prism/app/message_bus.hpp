#pragma once

#include "prism/contracts/app_module.h"
#include "prism/protocols/common.hpp"

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>

namespace prism::app {

class StateBatchGuard {
public:
    explicit StateBatchGuard(const PrismHostApiV1 *host) noexcept;
    ~StateBatchGuard() noexcept;

    StateBatchGuard(const StateBatchGuard &) = delete;
    StateBatchGuard &operator=(const StateBatchGuard &) = delete;

private:
    const PrismHostApiV1 *host_{nullptr};
    bool active_{false};
};

template <typename T> struct ServiceResult {
    svc::Status status{svc::Status::Ok};
    T value{};
    std::string diagnostic;
    int attached_fd{-1};

    bool Ok() const noexcept
    {
        return status == svc::Status::Ok;
    }
};

template <typename T>
concept ServiceRequestMessage = requires {
    { T::kServiceId } -> std::convertible_to<svc::ServiceId>;
    { T::kMethodId } -> std::convertible_to<std::uint32_t>;
    typename T::Reply;
};

template <typename T>
concept ServiceSubscriptionMessage = requires {
    { T::kServiceId } -> std::convertible_to<svc::ServiceId>;
    { T::kTopicId } -> std::convertible_to<std::uint32_t>;
    typename T::Event;
};

class MessageBus;

class CallGuard {
public:
    CallGuard() noexcept = default;
    CallGuard(MessageBus *bus, std::uint64_t req_id) noexcept;
    ~CallGuard() noexcept;

    CallGuard(const CallGuard &) = delete;
    CallGuard &operator=(const CallGuard &) = delete;

    CallGuard(CallGuard &&other) noexcept;
    CallGuard &operator=(CallGuard &&other) noexcept;

    std::uint64_t Id() const noexcept
    {
        return req_id_;
    }

    explicit operator bool() const noexcept
    {
        return req_id_ != 0;
    }

    void Release() noexcept
    {
        bus_ = nullptr;
        req_id_ = 0;
    }

    void Cancel() noexcept;

private:
    MessageBus *bus_{nullptr};
    std::uint64_t req_id_{0};
};

class ScopedSubscription {
public:
    ScopedSubscription() noexcept = default;
    ScopedSubscription(MessageBus *bus, std::uint64_t sub_id) noexcept;
    ~ScopedSubscription() noexcept;

    ScopedSubscription(const ScopedSubscription &) = delete;
    ScopedSubscription &operator=(const ScopedSubscription &) = delete;

    ScopedSubscription(ScopedSubscription &&other) noexcept;
    ScopedSubscription &operator=(ScopedSubscription &&other) noexcept;

    std::uint64_t Id() const noexcept
    {
        return sub_id_;
    }

    explicit operator bool() const noexcept
    {
        return sub_id_ != 0;
    }

    void Unsubscribe() noexcept;

private:
    MessageBus *bus_{nullptr};
    std::uint64_t sub_id_{0};
};

template <typename ReplyDto> struct TypedReplyDispatcher {
    std::function<void(ServiceResult<ReplyDto>)> callback;

    void operator()(const PrismServiceReplyV1 &reply) const
    {
        if (!callback) {
            return;
        }

        ServiceResult<ReplyDto> out;
        out.status = static_cast<svc::Status>(reply.status_code);
        out.attached_fd = reply.attached_fd;
        if (reply.diagnostic.data && reply.diagnostic.size > 0) {
            out.diagnostic.assign(reply.diagnostic.data, reply.diagnostic.size);
        }

        const std::span<const std::uint8_t> bytes(reply.payload.data, reply.payload.size);
        if (out.status != svc::Status::Ok) {
            proto::ErrorDetail err;
            if (out.diagnostic.empty() && proto::DecodeDto(bytes, err)) {
                out.diagnostic = std::move(err.message);
            }
            callback(std::move(out));
            return;
        }

        if (!proto::DecodeDto(bytes, out.value)) {
            out.status = svc::Status::InternalError;
            out.diagnostic = "Failed to decode service reply DTO";
        }

        callback(std::move(out));
    }
};

template <typename EventDto> struct TypedEventDispatcher {
    std::function<void(const EventDto &, int)> callback;

    void operator()(const PrismServiceEventV1 &event) const
    {
        if (!callback) {
            return;
        }

        EventDto dto;
        const std::span<const std::uint8_t> bytes(event.payload.data, event.payload.size);
        if (proto::DecodeDto(bytes, dto)) {
            callback(dto, event.attached_fd);
        }
    }
};

class MessageBus {
public:
    using RawReplyHandler = std::function<void(const PrismServiceReplyV1 &)>;
    using RawEventHandler = std::function<void(const PrismServiceEventV1 &)>;

    explicit MessageBus(const PrismHostApiV1 *host) noexcept;
    ~MessageBus() noexcept;

    MessageBus(const MessageBus &) = delete;
    MessageBus &operator=(const MessageBus &) = delete;

    bool Available() const noexcept;
    std::string ExportParentWindow() const;

    std::uint64_t InvokeRaw(svc::ServiceId service, std::uint32_t method_id,
                            std::span<const std::uint8_t> payload, RawReplyHandler on_reply,
                            int attached_fd = -1);
    void CancelCall(std::uint64_t req_id) noexcept;

    std::uint64_t SubscribeRaw(svc::ServiceId service, std::uint32_t topic_id,
                               std::span<const std::uint8_t> filter_payload,
                               RawEventHandler on_event);
    void Unsubscribe(std::uint64_t sub_id) noexcept;
    void CancelAll() noexcept;

    void OnServiceReply(const PrismServiceReplyV1 &reply);
    void OnServiceEvent(const PrismServiceEventV1 &event);

    template <ServiceRequestMessage Req>
    CallGuard Send(const Req &req, std::function<void(ServiceResult<typename Req::Reply>)> on_reply,
                   int attached_fd = -1)
    {
        const auto bytes = proto::EncodeDto(req);
        const std::uint64_t id =
            InvokeRaw(Req::kServiceId, Req::kMethodId, bytes,
                      TypedReplyDispatcher<typename Req::Reply>{std::move(on_reply)}, attached_fd);
        return CallGuard(this, id);
    }

    template <ServiceSubscriptionMessage Sub>
    ScopedSubscription Subscribe(const Sub &filter,
                                 std::function<void(const typename Sub::Event &, int)> on_event)
    {
        const auto bytes = proto::EncodeDto(filter);
        const std::uint64_t id =
            SubscribeRaw(Sub::kServiceId, Sub::kTopicId, bytes,
                         TypedEventDispatcher<typename Sub::Event>{std::move(on_event)});
        return ScopedSubscription(this, id);
    }

private:
    const PrismHostApiV1 *host_{nullptr};
    std::unordered_map<std::uint64_t, RawReplyHandler> pending_calls_;
    std::unordered_map<std::uint64_t, RawEventHandler> subscriptions_;
};

} // namespace prism::app
