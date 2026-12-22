#include "broker_service.hpp"

#include "prism/protocols/broker_descriptor.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <utility>

namespace prism::svc {

namespace {

static std::uint64_t NowEpochMs() noexcept
{
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

} // namespace

bool BrokerPolicyEngine::RegisterService(ServiceDescriptor descriptor)
{
    return RegisterOwnedService(OwnedServiceDescriptor::FromStatic(descriptor));
}

bool BrokerPolicyEngine::RegisterOwnedService(OwnedServiceDescriptor descriptor, std::string *error)
{
    const auto raw_id = static_cast<std::uint32_t>(descriptor.id);
    if (raw_id == 0U || descriptor.name.empty()) {
        if (error) {
            *error = "Invalid service descriptor";
        }
        return false;
    }

    const auto existing = services_.find(raw_id);
    if (existing != services_.end() && existing->second.name != descriptor.name) {
        std::cerr << "prismd: ServiceId hash collision between '" << existing->second.name
                  << "' and '" << descriptor.name << "' (id=" << raw_id << ")\n";
        if (error) {
            *error =
                "ServiceId hash collision with existing service '" + existing->second.name + "'";
        }
        return false;
    }

    services_[raw_id] = std::move(descriptor);
    return true;
}

bool BrokerPolicyEngine::UnregisterService(ServiceId id)
{
    return services_.erase(static_cast<std::uint32_t>(id)) > 0U;
}

const OwnedServiceDescriptor *BrokerPolicyEngine::FindService(ServiceId id) const noexcept
{
    const auto it = services_.find(static_cast<std::uint32_t>(id));
    if (it == services_.end()) {
        return nullptr;
    }
    return &it->second;
}

const OwnedMethodDescriptor *BrokerPolicyEngine::FindMethod(ServiceId service_id,
                                                            std::uint32_t method_id) const noexcept
{
    const auto *svc = FindService(service_id);
    if (!svc) {
        return nullptr;
    }

    for (const auto &method : svc->methods) {
        if (method.method_id == method_id && method.mode != CallMode::EventTopic) {
            return &method;
        }
    }

    return nullptr;
}

std::vector<const OwnedServiceDescriptor *> BrokerPolicyEngine::AllServices() const
{
    std::vector<const OwnedServiceDescriptor *> result;
    result.reserve(services_.size());
    for (const auto &[id, desc] : services_) {
        (void)id;
        result.push_back(&desc);
    }

    std::sort(result.begin(), result.end(),
              [](const OwnedServiceDescriptor *a, const OwnedServiceDescriptor *b) {
                  return a->name < b->name;
              });
    return result;
}

bool BrokerPolicyEngine::HasCapability(const PeerIdentity &peer,
                                       std::string_view capability) noexcept
{
    if (capability.empty() || peer.privileged) {
        return true;
    }

    for (const auto &owned : peer.capabilities) {
        if (owned == capability) {
            return true;
        }
    }

    return false;
}

AccessDecision BrokerPolicyEngine::EvaluateCall(const PeerIdentity &peer, ServiceId service_id,
                                                std::uint32_t method_id)
{
    const auto *svc = FindService(service_id);
    if (!svc) {
        RecordAudit(peer, service_id, method_id, Status::NotFound, "unknown service");
        return {Status::NotFound, "Unknown service"};
    }

    if (!svc->implemented) {
        RecordAudit(peer, service_id, method_id, Status::Unavailable, "service not yet active");
        return {Status::Unavailable,
                "Service contract frozen; implementation scheduled in Stage 2.5"};
    }

    const auto *method = FindMethod(service_id, method_id);
    if (!method) {
        RecordAudit(peer, service_id, method_id, Status::NotFound, "unknown method");
        return {Status::NotFound, "Unknown method"};
    }

    if (!HasCapability(peer, method->capability)) {
        const std::string reason = "Missing required capability '" + method->capability + "'";
        RecordAudit(peer, service_id, method_id, Status::PermissionDenied, reason);
        return {Status::PermissionDenied, reason};
    }

    if (method->risk == RiskLevel::High && !peer.privileged) {
        RecordAudit(peer, service_id, method_id, Status::RequiresConfirmation,
                    "high risk action requires privilege or confirmation");
        return {Status::RequiresConfirmation,
                "High-risk operation requires privileged caller or user confirmation"};
    }

    RecordAudit(peer, service_id, method_id, Status::Ok, method->name);
    return {Status::Ok, {}};
}

AccessDecision BrokerPolicyEngine::EvaluateSubscribe(const PeerIdentity &peer, ServiceId service_id,
                                                     std::uint32_t topic_id)
{
    const auto *svc = FindService(service_id);
    if (!svc) {
        return {Status::NotFound, "Unknown service"};
    }

    if (!svc->implemented) {
        return {Status::Unavailable,
                "Service contract frozen; implementation scheduled in Stage 2.5"};
    }

    for (const auto &method : svc->methods) {
        if (method.method_id == topic_id && method.mode == CallMode::EventTopic) {
            if (!HasCapability(peer, method.capability)) {
                const std::string reason =
                    "Missing capability '" + method.capability + "' for topic";
                RecordAudit(peer, service_id, topic_id, Status::PermissionDenied, reason);
                return {Status::PermissionDenied, reason};
            }
            RecordAudit(peer, service_id, topic_id, Status::Ok, method.name);
            return {Status::Ok, {}};
        }
    }

    return {Status::NotFound, "Unknown event topic"};
}

void BrokerPolicyEngine::RecordAudit(const PeerIdentity &peer, ServiceId service_id,
                                     std::uint32_t method_id, Status status, std::string detail)
{
    if (audit_log_.size() >= kMaxAuditEntries) {
        audit_log_.pop_front();
    }

    audit_log_.push_back({NowEpochMs(), peer.pid, peer.app_id,
                          static_cast<std::uint32_t>(service_id), method_id,
                          static_cast<std::uint32_t>(status), std::move(detail)});
}

std::vector<proto::broker::AuditEntry> BrokerPolicyEngine::AuditSnapshot() const
{
    return std::vector<proto::broker::AuditEntry>(audit_log_.begin(), audit_log_.end());
}

BrokerService::BrokerService(BrokerPolicyEngine &policy, ContextUpdater context_updater,
                             WorkerRegistrar worker_registrar, WorkerRevoker worker_revoker,
                             ServiceRegistrar service_registrar,
                             ServiceUnregistrar service_unregistrar)
    : policy_(policy), context_updater_(std::move(context_updater)),
      worker_registrar_(std::move(worker_registrar)), worker_revoker_(std::move(worker_revoker)),
      service_registrar_(std::move(service_registrar)),
      service_unregistrar_(std::move(service_unregistrar))
{
}

ServiceDescriptor BrokerService::Descriptor() const noexcept
{
    return proto::broker::kServiceDescriptor;
}

void BrokerService::HandleCall(const ServiceCallContext &ctx)
{
    using Method = proto::broker::Method;
    static constexpr std::array<std::pair<Method, MethodHandler>, 8> kHandlers = {{
        {Method::ListServices, &BrokerService::HandleListServices},
        {Method::DescribeService, &BrokerService::HandleDescribeService},
        {Method::GetAuditLog, &BrokerService::HandleGetAuditLog},
        {Method::RegisterClientContext, &BrokerService::HandleRegisterContext},
        {Method::RegisterWorkerIdentity, &BrokerService::HandleRegisterWorker},
        {Method::RevokeWorkerIdentity, &BrokerService::HandleRevokeWorker},
        {Method::RegisterService, &BrokerService::HandleRegisterService},
        {Method::UnregisterService, &BrokerService::HandleUnregisterService},
    }};

    const auto method = static_cast<Method>(ctx.method_id);
    for (const auto &[key, handler] : kHandlers) {
        if (key == method) {
            (this->*handler)(ctx);
            return;
        }
    }

    ctx.ReplyError(Status::NotFound, "Unknown broker method");
}

Status BrokerService::HandleSubscribe(const ServiceSubscribeContext &ctx)
{
    if (ctx.topic_id != static_cast<std::uint32_t>(proto::broker::Topic::ServicesChanged)) {
        return Status::NotFound;
    }

    service_watchers_.push_back({ctx.client_id, ctx.sub_id, ctx.responder});
    return Status::Ok;
}

void BrokerService::HandleUnsubscribe(ClientId client_id, std::uint64_t sub_id)
{
    std::erase_if(service_watchers_, [client_id, sub_id](const ServiceWatcher &w) {
        return w.client_id == client_id && w.sub_id == sub_id;
    });
}

void BrokerService::OnClientDisconnected(ClientId client_id)
{
    std::erase_if(service_watchers_,
                  [client_id](const ServiceWatcher &w) { return w.client_id == client_id; });
}

void BrokerService::NotifyServiceChanged(ServiceId service_id, std::string_view name, bool online,
                                         std::string_view summary)
{
    if (service_watchers_.empty()) {
        return;
    }

    proto::broker::ServiceChangedEvent ev;
    ev.service_id = static_cast<std::uint32_t>(service_id);
    ev.name = std::string(name);
    ev.online = online;
    ev.summary = std::string(summary);
    const auto payload = proto::EncodeDto(ev);

    const auto watchers = service_watchers_;
    for (const auto &watcher : watchers) {
        if (watcher.responder) {
            watcher.responder->EmitEvent(
                watcher.client_id, watcher.sub_id, proto::broker::kServiceId,
                static_cast<std::uint32_t>(proto::broker::Topic::ServicesChanged), payload);
        }
    }
}

void BrokerService::HandleListServices(const ServiceCallContext &ctx)
{
    proto::broker::ListServicesReply reply;
    for (const auto *svc : policy_.AllServices()) {
        reply.services.push_back({static_cast<std::uint32_t>(svc->id), svc->name, svc->summary,
                                  svc->implemented,
                                  static_cast<std::uint32_t>(svc->methods.size())});
    }

    ctx.ReplyDto(reply);
}

void BrokerService::HandleDescribeService(const ServiceCallContext &ctx)
{
    proto::broker::Describe req;
    if (!proto::DecodeDto(ctx.payload, req)) {
        ctx.ReplyError(Status::InvalidArgument, "Invalid describe request");
        return;
    }

    const auto *svc = policy_.FindService(static_cast<ServiceId>(req.service_id));
    if (!svc) {
        ctx.ReplyError(Status::NotFound, "Service not registered");
        return;
    }

    proto::broker::DescribeReply reply;
    reply.service_id = static_cast<std::uint32_t>(svc->id);
    reply.name = svc->name;
    reply.summary = svc->summary;
    reply.implemented = svc->implemented;

    for (const auto &method : svc->methods) {
        reply.methods.push_back({method.method_id, method.name, method.capability,
                                 std::string(RiskLevelName(method.risk)),
                                 std::string(CallModeName(method.mode)), method.input_schema,
                                 method.output_schema, method.summary});
    }

    ctx.ReplyDto(reply);
}

void BrokerService::HandleGetAuditLog(const ServiceCallContext &ctx)
{
    proto::broker::AuditLogReply reply;
    reply.entries = policy_.AuditSnapshot();
    ctx.ReplyDto(reply);
}

void BrokerService::HandleRegisterContext(const ServiceCallContext &ctx)
{
    proto::broker::RegisterContext req;
    if (!proto::DecodeDto(ctx.payload, req) || req.app_id.empty()) {
        ctx.ReplyError(Status::InvalidArgument, "app_id is required");
        return;
    }

    PeerIdentity updated;
    if (!context_updater_ || !context_updater_(ctx.client_id, req, updated)) {
        ctx.ReplyError(Status::PermissionDenied, "Client context already locked or rejected");
        return;
    }

    proto::broker::RegisterContextReply reply{true, updated.pid, updated.uid};
    ctx.ReplyDto(reply);
}

void BrokerService::HandleRegisterWorker(const ServiceCallContext &ctx)
{
    proto::broker::RegisterWorker req;
    if (!proto::DecodeDto(ctx.payload, req) || req.worker_pid <= 1U || req.app_id.empty()) {
        ctx.ReplyError(Status::InvalidArgument, "worker_pid and app_id are required");
        return;
    }

    const Status status =
        worker_registrar_ ? worker_registrar_(ctx.client_id, req) : Status::PermissionDenied;
    if (status != Status::Ok) {
        ctx.ReplyError(status, "Unauthorized or invalid worker identity registration");
        return;
    }

    ctx.ReplyDto(proto::broker::RegisterWorkerReply{true, req.worker_pid});
}

void BrokerService::HandleRevokeWorker(const ServiceCallContext &ctx)
{
    proto::broker::RevokeWorker req;
    if (!proto::DecodeDto(ctx.payload, req) || req.worker_pid <= 1U) {
        ctx.ReplyError(Status::InvalidArgument, "worker_pid is required");
        return;
    }

    bool revoked = false;
    const Status status =
        worker_revoker_ ? worker_revoker_(ctx.client_id, req, revoked) : Status::PermissionDenied;
    if (status != Status::Ok) {
        ctx.ReplyError(status, "Unauthorized worker identity revocation");
        return;
    }

    ctx.ReplyDto(proto::broker::RevokeWorkerReply{revoked});
}

void BrokerService::HandleRegisterService(const ServiceCallContext &ctx)
{
    proto::broker::RegisterService req;
    if (!proto::DecodeDto(ctx.payload, req) || req.name.empty()) {
        ctx.ReplyError(Status::InvalidArgument, "Invalid register_service payload");
        return;
    }

    if (!service_registrar_) {
        ctx.ReplyError(Status::Unavailable, "Dynamic service registration is disabled");
        return;
    }

    const DynamicRegisterResult res = service_registrar_(ctx.client_id, req);
    if (res.status != Status::Ok) {
        ctx.ReplyError(res.status, res.detail.empty() ? "Service registration failed" : res.detail);
        return;
    }

    ctx.ReplyDto(
        proto::broker::RegisterServiceReply{true, static_cast<std::uint32_t>(res.service_id)});
}

void BrokerService::HandleUnregisterService(const ServiceCallContext &ctx)
{
    proto::broker::UnregisterService req;
    if (!proto::DecodeDto(ctx.payload, req) || req.service_id == 0U) {
        ctx.ReplyError(Status::InvalidArgument, "service_id is required");
        return;
    }

    if (!service_unregistrar_) {
        ctx.ReplyError(Status::Unavailable, "Dynamic service registration is disabled");
        return;
    }

    bool unregistered = false;
    const Status status =
        service_unregistrar_(ctx.client_id, static_cast<ServiceId>(req.service_id), unregistered);
    if (status != Status::Ok) {
        ctx.ReplyError(status, "Cannot unregister service not owned by caller");
        return;
    }

    ctx.ReplyDto(proto::broker::UnregisterServiceReply{unregistered});
}

} // namespace prism::svc
