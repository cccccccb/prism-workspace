#include "prism/svc/service_provider.hpp"

namespace prism::svc {

ServiceProviderHost::ServiceProviderHost(ServiceClientConnection &conn) : conn_(conn)
{
    conn_.SetProviderHandlers(CallAdapter{this}, CancelAdapter{this}, SubscribeAdapter{this},
                              UnsubscribeAdapter{this});
}

ServiceProviderHost::~ServiceProviderHost()
{
    conn_.SetProviderHandlers({}, {}, {}, {});
}

std::uint64_t ServiceProviderHost::RegisterService(const proto::broker::RegisterService &spec,
                                                   IServiceProviderHandler *handler)
{
    if (!handler || spec.name.empty() || !conn_.Connected()) {
        return 0U;
    }

    const ServiceId id = ServiceIdFromName(spec.name);
    handlers_[static_cast<std::uint32_t>(id)] = handler;

    const auto payload = proto::EncodeDto(spec);
    const std::uint64_t req_id =
        conn_.SendCall(proto::broker::kServiceId,
                       static_cast<std::uint32_t>(proto::broker::Method::RegisterService), payload,
                       static_cast<std::uint8_t>(FrameFlags::JsonDto), -1);
    if (req_id == 0U) {
        handlers_.erase(static_cast<std::uint32_t>(id));
    }
    return req_id;
}

std::uint64_t ServiceProviderHost::UnregisterService(ServiceId service_id)
{
    handlers_.erase(static_cast<std::uint32_t>(service_id));
    if (!conn_.Connected()) {
        return 0U;
    }

    proto::broker::UnregisterService req;
    req.service_id = static_cast<std::uint32_t>(service_id);
    const auto payload = proto::EncodeDto(req);
    return conn_.SendCall(proto::broker::kServiceId,
                          static_cast<std::uint32_t>(proto::broker::Method::UnregisterService),
                          payload, static_cast<std::uint8_t>(FrameFlags::JsonDto), -1);
}

void ServiceProviderHost::DetachHandler(ServiceId service_id)
{
    handlers_.erase(static_cast<std::uint32_t>(service_id));
}

bool ServiceProviderHost::EmitEvent(std::uint64_t proxy_sub_id, ServiceId service_id,
                                    std::uint32_t topic_id, std::span<const std::uint8_t> payload,
                                    int attached_fd)
{
    if (proxy_sub_id == 0U) {
        return false;
    }
    return conn_.SendEvent(proxy_sub_id, service_id, topic_id, payload,
                           static_cast<std::uint8_t>(FrameFlags::JsonDto), attached_fd);
}

bool ServiceProviderHost::BroadcastEvent(ServiceId service_id, std::uint32_t topic_id,
                                         std::span<const std::uint8_t> payload, int attached_fd)
{
    return conn_.SendEvent(0U, service_id, topic_id, payload,
                           static_cast<std::uint8_t>(FrameFlags::JsonDto), attached_fd);
}

void ServiceProviderHost::OnCallFrame(const Frame &frame)
{
    const auto it = handlers_.find(frame.header.service_id);
    if (it == handlers_.end() || !it->second) {
        const proto::ErrorDetail detail{"No local handler registered for service"};
        const auto encoded = proto::EncodeDto(detail);
        conn_.SendReply(frame.header.req_id, static_cast<ServiceId>(frame.header.service_id),
                        frame.header.method_id, Status::NotFound, encoded,
                        static_cast<std::uint8_t>(FrameFlags::JsonDto), -1);
        return;
    }

    CallerContext caller;
    std::span<const std::uint8_t> inner_payload(frame.payload);
    if (HasFlag(frame.header.flags, FrameFlags::ProxyEnvelope)) {
        if (!DecodeProxyEnvelope(frame.payload, caller, inner_payload)) {
            const proto::ErrorDetail detail{"Malformed ProxyEnvelope from broker"};
            const auto encoded = proto::EncodeDto(detail);
            conn_.SendReply(frame.header.req_id, static_cast<ServiceId>(frame.header.service_id),
                            frame.header.method_id, Status::InvalidArgument, encoded,
                            static_cast<std::uint8_t>(FrameFlags::JsonDto), -1);
            return;
        }
    }

    const ProviderCallContext ctx{
        frame.header.req_id,    static_cast<ServiceId>(frame.header.service_id),
        frame.header.method_id, frame.header.flags,
        std::move(caller),      inner_payload,
        frame.attached_fd,      &conn_};
    it->second->HandleCall(ctx);
}

void ServiceProviderHost::OnCancelFrame(const Frame &frame)
{
    const auto it = handlers_.find(frame.header.service_id);
    if (it == handlers_.end() || !it->second) {
        return;
    }

    if (HasFlag(frame.header.flags, FrameFlags::PeerDisconnected)) {
        CallerContext caller;
        std::span<const std::uint8_t> unused;
        if (HasFlag(frame.header.flags, FrameFlags::ProxyEnvelope) &&
            DecodeProxyEnvelope(frame.payload, caller, unused)) {
            it->second->OnCallerDisconnected(caller);
        }
        return;
    }

    it->second->HandleCancel(frame.header.req_id);
}

void ServiceProviderHost::OnSubscribeFrame(const Frame &frame)
{
    const auto it = handlers_.find(frame.header.service_id);
    if (it == handlers_.end() || !it->second) {
        const proto::ErrorDetail detail{"No local handler registered for service"};
        const auto encoded = proto::EncodeDto(detail);
        conn_.SendReply(frame.header.req_id, static_cast<ServiceId>(frame.header.service_id),
                        frame.header.method_id, Status::NotFound, encoded,
                        static_cast<std::uint8_t>(FrameFlags::JsonDto), -1);
        return;
    }

    CallerContext caller;
    std::span<const std::uint8_t> filter_payload(frame.payload);
    if (HasFlag(frame.header.flags, FrameFlags::ProxyEnvelope)) {
        if (!DecodeProxyEnvelope(frame.payload, caller, filter_payload)) {
            const proto::ErrorDetail detail{"Malformed ProxyEnvelope in Subscribe"};
            const auto encoded = proto::EncodeDto(detail);
            conn_.SendReply(frame.header.req_id, static_cast<ServiceId>(frame.header.service_id),
                            frame.header.method_id, Status::InvalidArgument, encoded,
                            static_cast<std::uint8_t>(FrameFlags::JsonDto), -1);
            return;
        }
    }

    const ProviderSubscribeContext ctx{
        frame.header.req_id,    static_cast<ServiceId>(frame.header.service_id),
        frame.header.method_id, std::move(caller),
        filter_payload,         &conn_};
    it->second->HandleSubscribe(ctx);
}

void ServiceProviderHost::OnUnsubscribeFrame(const Frame &frame)
{
    const auto it = handlers_.find(frame.header.service_id);
    if (it == handlers_.end() || !it->second) {
        return;
    }
    it->second->HandleUnsubscribe(frame.header.req_id);
}

} // namespace prism::svc
