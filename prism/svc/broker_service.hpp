#pragma once

#include "prism/protocols/broker.hpp"
#include "prism/svc/service_module.hpp"

#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace prism::svc {

struct AccessDecision {
    Status status{Status::Ok};
    std::string detail;
};

class BrokerPolicyEngine {
public:
    void RegisterService(ServiceDescriptor descriptor);
    const ServiceDescriptor *FindService(ServiceId id) const noexcept;
    const MethodDescriptor *FindMethod(ServiceId service_id,
                                       std::uint32_t method_id) const noexcept;

    std::vector<ServiceDescriptor> AllServices() const;

    AccessDecision EvaluateCall(const PeerIdentity &peer, ServiceId service_id,
                                std::uint32_t method_id);
    AccessDecision EvaluateSubscribe(const PeerIdentity &peer, ServiceId service_id,
                                     std::uint32_t topic_id);

    void RecordAudit(const PeerIdentity &peer, ServiceId service_id, std::uint32_t method_id,
                     Status status, std::string detail);
    std::vector<proto::broker::AuditEntry> AuditSnapshot() const;

private:
    static bool HasCapability(const PeerIdentity &peer, std::string_view capability) noexcept;

    std::unordered_map<std::uint32_t, ServiceDescriptor> services_;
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

    BrokerService(BrokerPolicyEngine &policy, ContextUpdater context_updater,
                  WorkerRegistrar worker_registrar = {}, WorkerRevoker worker_revoker = {});

    ServiceDescriptor Descriptor() const noexcept override;
    void HandleCall(const ServiceCallContext &ctx) override;

private:
    using MethodHandler = void (BrokerService::*)(const ServiceCallContext &);

    void HandleListServices(const ServiceCallContext &ctx);
    void HandleDescribeService(const ServiceCallContext &ctx);
    void HandleGetAuditLog(const ServiceCallContext &ctx);
    void HandleRegisterContext(const ServiceCallContext &ctx);
    void HandleRegisterWorker(const ServiceCallContext &ctx);
    void HandleRevokeWorker(const ServiceCallContext &ctx);

    BrokerPolicyEngine &policy_;
    ContextUpdater context_updater_;
    WorkerRegistrar worker_registrar_;
    WorkerRevoker worker_revoker_;
};

} // namespace prism::svc
