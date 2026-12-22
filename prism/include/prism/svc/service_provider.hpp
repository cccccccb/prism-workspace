#pragma once

#include "prism/protocols/broker.hpp"
#include "prism/protocols/common.hpp"
#include "prism/svc/protocol.hpp"
#include "prism/svc/transport.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace prism::svc {

struct ProviderCallContext {
    std::uint64_t proxy_req_id{0};
    ServiceId service_id{kInvalidServiceId};
    std::uint32_t method_id{0};
    std::uint8_t flags{0};
    CallerContext caller;
    std::span<const std::uint8_t> payload;
    int attached_fd{-1};
    ServiceClientConnection *conn{nullptr};

    bool ReplyOk(std::span<const std::uint8_t> body, int fd = -1) const
    {
        return conn && conn->SendReply(proxy_req_id, service_id, method_id, Status::Ok, body,
                                       static_cast<std::uint8_t>(FrameFlags::JsonDto), fd);
    }

    template <typename Dto> bool ReplyDto(const Dto &dto, int fd = -1) const
    {
        const auto encoded = proto::EncodeDto(dto);
        return ReplyOk(encoded, fd);
    }

    bool ReplyError(Status status, std::string_view message) const
    {
        if (!conn) {
            return false;
        }
        const proto::ErrorDetail detail{std::string(message)};
        const auto encoded = proto::EncodeDto(detail);
        return conn->SendReply(proxy_req_id, service_id, method_id, status, encoded,
                               static_cast<std::uint8_t>(FrameFlags::JsonDto), -1);
    }
};

struct ProviderSubscribeContext {
    std::uint64_t proxy_sub_id{0};
    ServiceId service_id{kInvalidServiceId};
    std::uint32_t topic_id{0};
    CallerContext caller;
    std::span<const std::uint8_t> filter_payload;
    ServiceClientConnection *conn{nullptr};

    bool Accept() const
    {
        return conn && conn->SendReply(proxy_sub_id, service_id, topic_id, Status::Ok, {},
                                       static_cast<std::uint8_t>(FrameFlags::JsonDto), -1);
    }

    bool Reject(Status status, std::string_view message) const
    {
        if (!conn) {
            return false;
        }
        const proto::ErrorDetail detail{std::string(message)};
        const auto encoded = proto::EncodeDto(detail);
        return conn->SendReply(proxy_sub_id, service_id, topic_id, status, encoded,
                               static_cast<std::uint8_t>(FrameFlags::JsonDto), -1);
    }
};

class IServiceProviderHandler {
public:
    virtual ~IServiceProviderHandler() = default;

    virtual void HandleCall(const ProviderCallContext &ctx) = 0;

    virtual void HandleCancel(std::uint64_t)
    {
    }

    virtual void HandleSubscribe(const ProviderSubscribeContext &ctx)
    {
        ctx.Reject(Status::NotFound, "Unsupported topic");
    }

    virtual void HandleUnsubscribe(std::uint64_t)
    {
    }

    virtual void OnCallerDisconnected(const CallerContext &)
    {
    }
};

class ServiceProviderHost {
public:
    explicit ServiceProviderHost(ServiceClientConnection &conn);
    ~ServiceProviderHost();

    ServiceProviderHost(const ServiceProviderHost &) = delete;
    ServiceProviderHost &operator=(const ServiceProviderHost &) = delete;

    std::uint64_t RegisterService(const proto::broker::RegisterService &spec,
                                  IServiceProviderHandler *handler);
    std::uint64_t UnregisterService(ServiceId service_id);
    void DetachHandler(ServiceId service_id);

    bool EmitEvent(std::uint64_t proxy_sub_id, ServiceId service_id, std::uint32_t topic_id,
                   std::span<const std::uint8_t> payload, int attached_fd = -1);

    template <typename Dto>
    bool EmitEventDto(std::uint64_t proxy_sub_id, ServiceId service_id, std::uint32_t topic_id,
                      const Dto &dto, int attached_fd = -1)
    {
        const auto encoded = proto::EncodeDto(dto);
        return EmitEvent(proxy_sub_id, service_id, topic_id, encoded, attached_fd);
    }

    bool BroadcastEvent(ServiceId service_id, std::uint32_t topic_id,
                        std::span<const std::uint8_t> payload, int attached_fd = -1);

    template <typename Dto>
    bool BroadcastEventDto(ServiceId service_id, std::uint32_t topic_id, const Dto &dto,
                           int attached_fd = -1)
    {
        const auto encoded = proto::EncodeDto(dto);
        return BroadcastEvent(service_id, topic_id, encoded, attached_fd);
    }

private:
    struct CallAdapter {
        ServiceProviderHost *host{nullptr};

        void operator()(const Frame &frame) const
        {
            host->OnCallFrame(frame);
        }
    };

    struct CancelAdapter {
        ServiceProviderHost *host{nullptr};

        void operator()(const Frame &frame) const
        {
            host->OnCancelFrame(frame);
        }
    };

    struct SubscribeAdapter {
        ServiceProviderHost *host{nullptr};

        void operator()(const Frame &frame) const
        {
            host->OnSubscribeFrame(frame);
        }
    };

    struct UnsubscribeAdapter {
        ServiceProviderHost *host{nullptr};

        void operator()(const Frame &frame) const
        {
            host->OnUnsubscribeFrame(frame);
        }
    };

    void OnCallFrame(const Frame &frame);
    void OnCancelFrame(const Frame &frame);
    void OnSubscribeFrame(const Frame &frame);
    void OnUnsubscribeFrame(const Frame &frame);

    ServiceClientConnection &conn_;
    std::unordered_map<std::uint32_t, IServiceProviderHandler *> handlers_;
};

} // namespace prism::svc
