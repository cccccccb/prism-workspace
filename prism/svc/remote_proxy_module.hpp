#pragma once

#include "prism/svc/service_module.hpp"

#include <cstdint>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace prism::svc {

class ProviderTransport {
public:
    virtual ~ProviderTransport() = default;

    virtual bool SendFrameToClient(ClientId client_id, const Frame &frame) = 0;
    virtual void RemoveCallerSubscription(ClientId caller_id, std::uint64_t caller_sub_id) = 0;
};

class RemoteProxyModule final : public IServiceModule {
public:
    RemoteProxyModule(OwnedServiceDescriptor descriptor, ClientId provider_client_id,
                      ProviderTransport &transport, ServiceResponder &responder);

    ServiceDescriptor Descriptor() const noexcept override;
    void HandleCall(const ServiceCallContext &ctx) override;
    Status HandleSubscribe(const ServiceSubscribeContext &ctx) override;
    void HandleUnsubscribe(ClientId client_id, std::uint64_t sub_id) override;
    void HandleCancel(ClientId client_id, std::uint64_t req_id) override;
    void OnClientDisconnected(ClientId client_id) override;

    ClientId ProviderClientId() const noexcept
    {
        return provider_client_id_;
    }

    const OwnedServiceDescriptor &OwnedDescriptor() const noexcept
    {
        return descriptor_;
    }

    bool ForwardCall(const ServiceCallContext &caller_ctx, std::uint32_t target_method_id,
                     std::span<const std::uint8_t> target_payload);
    bool OnProviderReply(const Frame &frame);
    bool OnProviderEvent(const Frame &frame);
    void FailAllPending(std::string_view reason);

private:
    struct PendingCall {
        ClientId caller_client_id{0};
        std::uint64_t caller_req_id{0};
        ServiceId reply_service_id{kInvalidServiceId};
        std::uint32_t reply_method_id{0};
        std::uint32_t target_method_id{0};
    };

    struct ActiveSubscription {
        ClientId caller_client_id{0};
        std::uint64_t caller_sub_id{0};
        std::uint32_t topic_id{0};
        bool confirmed{false};
    };

    struct ClientReqKey {
        ClientId client_id{0};
        std::uint64_t req_id{0};

        bool operator==(const ClientReqKey &other) const noexcept = default;
    };

    struct ClientReqKeyHash {
        std::size_t operator()(const ClientReqKey &k) const noexcept
        {
            const std::size_t h1 = std::hash<std::uint64_t>{}(k.client_id);
            const std::size_t h2 = std::hash<std::uint64_t>{}(k.req_id);
            return h1 ^ (h2 + 0x9e3779b97f4a7c15ULL + (h1 << 6U) + (h1 >> 2U));
        }
    };

    static CallerContext BuildCallerContext(ClientId client_id, std::uint64_t caller_req_id,
                                            const PeerIdentity &peer);
    void TrackCaller(ClientId client_id, const CallerContext &caller);

    OwnedServiceDescriptor descriptor_;
    std::vector<MethodDescriptor> method_views_;
    ClientId provider_client_id_{0};
    ProviderTransport &transport_;
    ServiceResponder &responder_;

    std::uint64_t next_proxy_id_{1};
    std::unordered_map<std::uint64_t, PendingCall> in_flight_;
    std::unordered_map<ClientReqKey, std::uint64_t, ClientReqKeyHash> caller_call_to_proxy_;
    std::unordered_map<std::uint64_t, ActiveSubscription> subscriptions_;
    std::unordered_map<ClientReqKey, std::uint64_t, ClientReqKeyHash> caller_sub_to_proxy_;
    std::unordered_map<ClientId, CallerContext> known_callers_;
};

} // namespace prism::svc
