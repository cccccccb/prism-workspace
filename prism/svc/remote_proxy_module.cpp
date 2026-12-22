#include "remote_proxy_module.hpp"

#include <utility>

namespace prism::svc {

RemoteProxyModule::RemoteProxyModule(OwnedServiceDescriptor descriptor, ClientId provider_client_id,
                                     ProviderTransport &transport, ServiceResponder &responder)
    : descriptor_(std::move(descriptor)), provider_client_id_(provider_client_id),
      transport_(transport), responder_(responder)
{
    method_views_.reserve(descriptor_.methods.size());
    for (const auto &method : descriptor_.methods) {
        method_views_.push_back(method.AsView());
    }
}

ServiceDescriptor RemoteProxyModule::Descriptor() const noexcept
{
    return {descriptor_.id, descriptor_.name, descriptor_.summary, descriptor_.implemented,
            method_views_};
}

CallerContext RemoteProxyModule::BuildCallerContext(ClientId client_id, std::uint64_t caller_req_id,
                                                    const PeerIdentity &peer)
{
    return {client_id, caller_req_id, peer.pid,          peer.uid,
            peer.gid,  peer.app_id,   peer.capabilities, peer.privileged};
}

void RemoteProxyModule::TrackCaller(ClientId client_id, const CallerContext &caller)
{
    known_callers_.insert_or_assign(client_id, caller);
}

void RemoteProxyModule::HandleCall(const ServiceCallContext &ctx)
{
    if (!ForwardCall(ctx, ctx.method_id, ctx.payload)) {
        ctx.ReplyError(Status::Unavailable, "Service provider transport unavailable");
    }
}

bool RemoteProxyModule::ForwardCall(const ServiceCallContext &caller_ctx,
                                    std::uint32_t target_method_id,
                                    std::span<const std::uint8_t> target_payload)
{
    if (!caller_ctx.peer) {
        return false;
    }

    const CallerContext caller =
        BuildCallerContext(caller_ctx.client_id, caller_ctx.req_id, *caller_ctx.peer);
    TrackCaller(caller_ctx.client_id, caller);

    const std::uint64_t proxy_req_id = next_proxy_id_++;
    Frame forward;
    forward.header.msg_type = static_cast<std::uint8_t>(MsgType::Call);
    forward.header.flags = static_cast<std::uint8_t>(static_cast<FrameFlags>(caller_ctx.flags) |
                                                     FrameFlags::ProxyEnvelope);
    forward.header.req_id = proxy_req_id;
    forward.header.service_id = static_cast<std::uint32_t>(descriptor_.id);
    forward.header.method_id = target_method_id;
    forward.payload = EncodeProxyEnvelope(caller, target_payload);
    forward.attached_fd = caller_ctx.attached_fd;

    if (!transport_.SendFrameToClient(provider_client_id_, forward)) {
        return false;
    }

    in_flight_.emplace(proxy_req_id,
                       PendingCall{caller_ctx.client_id, caller_ctx.req_id, caller_ctx.service_id,
                                   caller_ctx.method_id, target_method_id});
    caller_call_to_proxy_.insert_or_assign(ClientReqKey{caller_ctx.client_id, caller_ctx.req_id},
                                           proxy_req_id);
    return true;
}

Status RemoteProxyModule::HandleSubscribe(const ServiceSubscribeContext &ctx)
{
    if (!ctx.peer) {
        return Status::InternalError;
    }

    const CallerContext caller = BuildCallerContext(ctx.client_id, ctx.sub_id, *ctx.peer);
    TrackCaller(ctx.client_id, caller);

    const std::uint64_t proxy_sub_id = next_proxy_id_++;
    Frame forward;
    forward.header.msg_type = static_cast<std::uint8_t>(MsgType::Subscribe);
    forward.header.flags =
        static_cast<std::uint8_t>(FrameFlags::JsonDto | FrameFlags::ProxyEnvelope);
    forward.header.req_id = proxy_sub_id;
    forward.header.service_id = static_cast<std::uint32_t>(descriptor_.id);
    forward.header.method_id = ctx.topic_id;
    forward.payload = EncodeProxyEnvelope(caller, ctx.filter_payload);

    if (!transport_.SendFrameToClient(provider_client_id_, forward)) {
        return Status::Unavailable;
    }

    subscriptions_.emplace(proxy_sub_id,
                           ActiveSubscription{ctx.client_id, ctx.sub_id, ctx.topic_id, false});
    caller_sub_to_proxy_.insert_or_assign(ClientReqKey{ctx.client_id, ctx.sub_id}, proxy_sub_id);

    if (ctx.defer_reply) {
        *ctx.defer_reply = true;
    }
    return Status::Ok;
}

void RemoteProxyModule::HandleUnsubscribe(ClientId client_id, std::uint64_t sub_id)
{
    const auto key_it = caller_sub_to_proxy_.find(ClientReqKey{client_id, sub_id});
    if (key_it == caller_sub_to_proxy_.end()) {
        return;
    }

    const std::uint64_t proxy_sub_id = key_it->second;
    caller_sub_to_proxy_.erase(key_it);

    std::uint32_t topic_id = 0U;
    const auto sub_it = subscriptions_.find(proxy_sub_id);
    if (sub_it != subscriptions_.end()) {
        topic_id = sub_it->second.topic_id;
        subscriptions_.erase(sub_it);
    }

    Frame unsub;
    unsub.header.msg_type = static_cast<std::uint8_t>(MsgType::Unsubscribe);
    unsub.header.req_id = proxy_sub_id;
    unsub.header.service_id = static_cast<std::uint32_t>(descriptor_.id);
    unsub.header.method_id = topic_id;
    (void)transport_.SendFrameToClient(provider_client_id_, unsub);
}

void RemoteProxyModule::HandleCancel(ClientId client_id, std::uint64_t req_id)
{
    const auto key_it = caller_call_to_proxy_.find(ClientReqKey{client_id, req_id});
    if (key_it == caller_call_to_proxy_.end()) {
        return;
    }

    const std::uint64_t proxy_req_id = key_it->second;
    caller_call_to_proxy_.erase(key_it);

    std::uint32_t method_id = 0U;
    const auto call_it = in_flight_.find(proxy_req_id);
    if (call_it != in_flight_.end()) {
        method_id = call_it->second.target_method_id;
        in_flight_.erase(call_it);
    }

    Frame cancel;
    cancel.header.msg_type = static_cast<std::uint8_t>(MsgType::Cancel);
    cancel.header.req_id = proxy_req_id;
    cancel.header.service_id = static_cast<std::uint32_t>(descriptor_.id);
    cancel.header.method_id = method_id;
    (void)transport_.SendFrameToClient(provider_client_id_, cancel);
}

void RemoteProxyModule::OnClientDisconnected(ClientId client_id)
{
    if (client_id == provider_client_id_) {
        return;
    }

    std::vector<std::pair<std::uint64_t, std::uint32_t>> orphaned_calls;
    for (auto it = in_flight_.begin(); it != in_flight_.end();) {
        if (it->second.caller_client_id == client_id) {
            caller_call_to_proxy_.erase(ClientReqKey{client_id, it->second.caller_req_id});
            orphaned_calls.emplace_back(it->first, it->second.target_method_id);
            it = in_flight_.erase(it);
        } else {
            ++it;
        }
    }

    for (const auto &[proxy_req_id, method_id] : orphaned_calls) {
        Frame cancel;
        cancel.header.msg_type = static_cast<std::uint8_t>(MsgType::Cancel);
        cancel.header.req_id = proxy_req_id;
        cancel.header.service_id = static_cast<std::uint32_t>(descriptor_.id);
        cancel.header.method_id = method_id;
        (void)transport_.SendFrameToClient(provider_client_id_, cancel);
    }

    std::vector<std::pair<std::uint64_t, std::uint32_t>> orphaned_subs;
    for (auto it = subscriptions_.begin(); it != subscriptions_.end();) {
        if (it->second.caller_client_id == client_id) {
            caller_sub_to_proxy_.erase(ClientReqKey{client_id, it->second.caller_sub_id});
            orphaned_subs.emplace_back(it->first, it->second.topic_id);
            it = subscriptions_.erase(it);
        } else {
            ++it;
        }
    }

    for (const auto &[proxy_sub_id, topic_id] : orphaned_subs) {
        Frame unsub;
        unsub.header.msg_type = static_cast<std::uint8_t>(MsgType::Unsubscribe);
        unsub.header.req_id = proxy_sub_id;
        unsub.header.service_id = static_cast<std::uint32_t>(descriptor_.id);
        unsub.header.method_id = topic_id;
        (void)transport_.SendFrameToClient(provider_client_id_, unsub);
    }

    const auto known_it = known_callers_.find(client_id);
    if (known_it == known_callers_.end()) {
        return;
    }

    const CallerContext departed = std::move(known_it->second);
    known_callers_.erase(known_it);

    Frame peer_gone;
    peer_gone.header.msg_type = static_cast<std::uint8_t>(MsgType::Cancel);
    peer_gone.header.flags =
        static_cast<std::uint8_t>(FrameFlags::PeerDisconnected | FrameFlags::ProxyEnvelope);
    peer_gone.header.req_id = 0U;
    peer_gone.header.service_id = static_cast<std::uint32_t>(descriptor_.id);
    peer_gone.header.method_id = 0U;
    peer_gone.payload = EncodeProxyEnvelope(departed, {});
    (void)transport_.SendFrameToClient(provider_client_id_, peer_gone);
}

bool RemoteProxyModule::OnProviderReply(const Frame &frame)
{
    const auto call_it = in_flight_.find(frame.header.req_id);
    if (call_it != in_flight_.end()) {
        const PendingCall pending = call_it->second;
        in_flight_.erase(call_it);
        caller_call_to_proxy_.erase(ClientReqKey{pending.caller_client_id, pending.caller_req_id});

        const std::uint8_t clean_flags =
            frame.header.flags &
            ~static_cast<std::uint8_t>(FrameFlags::ProxyEnvelope | FrameFlags::PeerDisconnected);
        responder_.Reply(pending.caller_client_id, pending.caller_req_id, pending.reply_service_id,
                         pending.reply_method_id, static_cast<Status>(frame.header.status_code),
                         frame.payload, clean_flags, frame.attached_fd);
        return true;
    }

    const auto sub_it = subscriptions_.find(frame.header.req_id);
    if (sub_it == subscriptions_.end() || sub_it->second.confirmed) {
        return false;
    }

    const auto status = static_cast<Status>(frame.header.status_code);
    const ActiveSubscription sub = sub_it->second;
    if (status == Status::Ok) {
        sub_it->second.confirmed = true;
    } else {
        caller_sub_to_proxy_.erase(ClientReqKey{sub.caller_client_id, sub.caller_sub_id});
        subscriptions_.erase(sub_it);
        transport_.RemoveCallerSubscription(sub.caller_client_id, sub.caller_sub_id);
    }

    const std::uint8_t clean_flags =
        frame.header.flags &
        ~static_cast<std::uint8_t>(FrameFlags::ProxyEnvelope | FrameFlags::PeerDisconnected);
    responder_.Reply(sub.caller_client_id, sub.caller_sub_id, descriptor_.id, sub.topic_id, status,
                     frame.payload, clean_flags, -1);
    return true;
}

bool RemoteProxyModule::OnProviderEvent(const Frame &frame)
{
    const std::uint32_t topic_id = frame.header.method_id;
    const std::uint8_t clean_flags =
        frame.header.flags &
        ~static_cast<std::uint8_t>(FrameFlags::ProxyEnvelope | FrameFlags::PeerDisconnected);

    // Unicast event targeting one specific subscription handle.
    if (frame.header.req_id != 0U) {
        const auto sub_it = subscriptions_.find(frame.header.req_id);
        if (sub_it == subscriptions_.end() || !sub_it->second.confirmed ||
            sub_it->second.topic_id != topic_id) {
            return false;
        }
        responder_.EmitEvent(sub_it->second.caller_client_id, sub_it->second.caller_sub_id,
                             descriptor_.id, topic_id, frame.payload, clean_flags,
                             frame.attached_fd);
        return true;
    }

    // Broadcast event targeting every confirmed subscriber of this topic.
    std::vector<ActiveSubscription> targets;
    targets.reserve(subscriptions_.size());
    for (const auto &[proxy_sub_id, sub] : subscriptions_) {
        (void)proxy_sub_id;
        if (sub.confirmed && sub.topic_id == topic_id) {
            targets.push_back(sub);
        }
    }

    for (const auto &target : targets) {
        responder_.EmitEvent(target.caller_client_id, target.caller_sub_id, descriptor_.id,
                             topic_id, frame.payload, clean_flags, frame.attached_fd);
    }
    return true;
}

void RemoteProxyModule::FailAllPending(std::string_view reason)
{
    auto stale_calls = std::move(in_flight_);
    in_flight_.clear();
    caller_call_to_proxy_.clear();

    auto stale_subs = std::move(subscriptions_);
    subscriptions_.clear();
    caller_sub_to_proxy_.clear();
    known_callers_.clear();

    const proto::ErrorDetail err{std::string(reason)};
    const auto encoded = proto::EncodeDto(err);

    for (const auto &[proxy_req_id, call] : stale_calls) {
        (void)proxy_req_id;
        responder_.Reply(call.caller_client_id, call.caller_req_id, call.reply_service_id,
                         call.reply_method_id, Status::Unavailable, encoded,
                         static_cast<std::uint8_t>(FrameFlags::JsonDto), -1);
    }

    for (const auto &[proxy_sub_id, sub] : stale_subs) {
        (void)proxy_sub_id;
        transport_.RemoveCallerSubscription(sub.caller_client_id, sub.caller_sub_id);
        if (!sub.confirmed) {
            responder_.Reply(sub.caller_client_id, sub.caller_sub_id, descriptor_.id, sub.topic_id,
                             Status::Unavailable, encoded,
                             static_cast<std::uint8_t>(FrameFlags::JsonDto), -1);
        }
    }
}

} // namespace prism::svc
