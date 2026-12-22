#pragma once

#include "prism/protocols/broker.hpp"
#include "prism/svc/service_module.hpp"

#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace prism::svc {

struct AccessDecision {
    Status status{Status::Ok};
    std::string detail;
};

struct DynamicRegisterResult {
    Status status{Status::Ok};
    ServiceId service_id{kInvalidServiceId};
    std::string detail;
};

class BrokerPolicyEngine {
public:
    bool RegisterService(ServiceDescriptor descriptor);
    bool RegisterOwnedService(OwnedServiceDescriptor descriptor, std::string *error = nullptr);
    bool UnregisterService(ServiceId id);

    const OwnedServiceDescriptor *FindService(ServiceId id) const noexcept;
    const OwnedMethodDescriptor *FindMethod(ServiceId service_id,
                                            std::uint32_t method_id) const noexcept;

    std::vector<const OwnedServiceDescriptor *> AllServices() const;

    AccessDecision EvaluateCall(const PeerIdentity &peer, ServiceId service_id,
                                std::uint32_t method_id);
    AccessDecision EvaluateSubscribe(const PeerIdentity &peer, ServiceId service_id,
                                     std::uint32_t topic_id);

    void RecordAudit(const PeerIdentity &peer, ServiceId service_id, std::uint32_t method_id,
                     Status status, std::string detail);
    std::vector<proto::broker::AuditEntry> AuditSnapshot() const;

private:
    static bool HasCapability(const PeerIdentity &peer, std::string_view capability) noexcept;

    std::unordered_map<std::uint32_t, OwnedServiceDescriptor> services_;
    std::deque<proto::broker::AuditEntry> audit_log_;
    static constexpr std::size_t kMaxAuditEntries = 512;
};

class BrokerService final : public IServiceModule {
public:
    using ContextUpdater =
        std::function<bool(ClientId, const proto::broker::RegisterContext &, PeerIdentity &)>;
    using WorkerRegistrar = std::function<Status(ClientId, const proto::broker::RegisterWorker &)>;
    using WorkerRevoker =
        std::function<Status(ClientId, const proto::broker::RevokeWorker &, bool &)>;
    using ServiceRegistrar =
        std::function<DynamicRegisterResult(ClientId, const proto::broker::RegisterService &)>;
    using ServiceUnregistrar = std::function<Status(ClientId, ServiceId, bool &)>;

    BrokerService(BrokerPolicyEngine &policy, ContextUpdater context_updater,
                  WorkerRegistrar worker_registrar = {}, WorkerRevoker worker_revoker = {},
                  ServiceRegistrar service_registrar = {},
                  ServiceUnregistrar service_unregistrar = {});

    ServiceDescriptor Descriptor() const noexcept override;
    void HandleCall(const ServiceCallContext &ctx) override;
    Status HandleSubscribe(const ServiceSubscribeContext &ctx) override;
    void HandleUnsubscribe(ClientId client_id, std::uint64_t sub_id) override;
    void OnClientDisconnected(ClientId client_id) override;

    void NotifyServiceChanged(ServiceId service_id, std::string_view name, bool online,
                              std::string_view summary);

private:
    using MethodHandler = void (BrokerService::*)(const ServiceCallContext &);

    struct ServiceWatcher {
        ClientId client_id{0};
        std::uint64_t sub_id{0};
        ServiceResponder *responder{nullptr};
    };

    void HandleListServices(const ServiceCallContext &ctx);
    void HandleDescribeService(const ServiceCallContext &ctx);
    void HandleGetAuditLog(const ServiceCallContext &ctx);
    void HandleRegisterContext(const ServiceCallContext &ctx);
    void HandleRegisterWorker(const ServiceCallContext &ctx);
    void HandleRevokeWorker(const ServiceCallContext &ctx);
    void HandleRegisterService(const ServiceCallContext &ctx);
    void HandleUnregisterService(const ServiceCallContext &ctx);

    BrokerPolicyEngine &policy_;
    ContextUpdater context_updater_;
    WorkerRegistrar worker_registrar_;
    WorkerRevoker worker_revoker_;
    ServiceRegistrar service_registrar_;
    ServiceUnregistrar service_unregistrar_;
    std::vector<ServiceWatcher> service_watchers_;
};

} // namespace prism::svc
