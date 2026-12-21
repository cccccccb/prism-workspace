#include "broker_service.hpp"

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

constexpr std::array<MethodDescriptor, 6> kBrokerMethods = {{
    {static_cast<std::uint32_t>(proto::broker::Method::ListServices), "broker.list_services", "",
     RiskLevel::Low, CallMode::Unary, "{}", "{\"services\":[]}",
     "List registered Prism backend services and implementation status"},
    {static_cast<std::uint32_t>(proto::broker::Method::DescribeService), "broker.describe", "",
     RiskLevel::Low, CallMode::Unary, "{\"service_id\":\"uint32\"}", "{\"methods\":[]}",
     "Describe a service schema for SDK discovery and Stage 3 MCP/Skill export"},
    {static_cast<std::uint32_t>(proto::broker::Method::GetAuditLog), "broker.audit_log",
     PRISM_SVC_CAP_BROKER_INSPECT, RiskLevel::Medium, CallMode::Unary, "{}", "{\"entries\":[]}",
     "Read recent deterministic policy broker audit records"},
    {static_cast<std::uint32_t>(proto::broker::Method::RegisterClientContext),
     "broker.register_context", "", RiskLevel::Low, CallMode::Unary,
     "{\"app_id\":\"string\",\"capabilities\":[]}", "{\"accepted\":\"bool\"}",
     "Bind process connection to authoritative or dev-authorized app identity"},
    {static_cast<std::uint32_t>(proto::broker::Method::RegisterWorkerIdentity),
     "broker.register_worker", "", RiskLevel::Low, CallMode::Unary,
     "{\"worker_pid\":\"uint32\",\"app_id\":\"string\",\"capabilities\":[],\"privileged\":"
     "\"bool\"}",
     "{\"accepted\":\"bool\",\"worker_pid\":\"uint32\"}",
     "Authoritatively bind a launched worker PID to manifest identity (trusted launcher only)"},
    {static_cast<std::uint32_t>(proto::broker::Method::RevokeWorkerIdentity),
     "broker.revoke_worker", "", RiskLevel::Low, CallMode::Unary, "{\"worker_pid\":\"uint32\"}",
     "{\"revoked\":\"bool\"}",
     "Revoke an exited worker PID from authoritative identity registry (trusted launcher only)"},
}};

} // namespace

void BrokerPolicyEngine::RegisterService(ServiceDescriptor descriptor)
{
    const auto raw_id = static_cast<std::uint32_t>(descriptor.id);
    const auto existing = services_.find(raw_id);
    if (existing != services_.end() && existing->second.name != descriptor.name) {
        std::cerr << "prismd: ServiceId hash collision between '" << existing->second.name
                  << "' and '" << descriptor.name << "' (id=" << raw_id << ")\n";
        return;
    }
    services_[raw_id] = descriptor;
}

const ServiceDescriptor *BrokerPolicyEngine::FindService(ServiceId id) const noexcept
{
    const auto it = services_.find(static_cast<std::uint32_t>(id));
    if (it == services_.end()) {
        return nullptr;
    }
    return &it->second;
}

const MethodDescriptor *BrokerPolicyEngine::FindMethod(ServiceId service_id,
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

std::vector<ServiceDescriptor> BrokerPolicyEngine::AllServices() const
{
    std::vector<ServiceDescriptor> result;
    result.reserve(services_.size());
    for (const auto &[id, desc] : services_) {
        (void)id;
        result.push_back(desc);
    }

    std::sort(
        result.begin(), result.end(),
        [](const ServiceDescriptor &a, const ServiceDescriptor &b) { return a.name < b.name; });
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
        const std::string reason =
            "Missing required capability '" + std::string(method->capability) + "'";
        RecordAudit(peer, service_id, method_id, Status::PermissionDenied, reason);
        return {Status::PermissionDenied, reason};
    }

    if (method->risk == RiskLevel::High && !peer.privileged) {
        RecordAudit(peer, service_id, method_id, Status::RequiresConfirmation,
                    "high risk action requires privilege or confirmation");
        return {Status::RequiresConfirmation,
                "High-risk operation requires privileged caller or user confirmation"};
    }

    RecordAudit(peer, service_id, method_id, Status::Ok, std::string(method->name));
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
                    "Missing capability '" + std::string(method.capability) + "' for topic";
                RecordAudit(peer, service_id, topic_id, Status::PermissionDenied, reason);
                return {Status::PermissionDenied, reason};
            }
            RecordAudit(peer, service_id, topic_id, Status::Ok, std::string(method.name));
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
                             WorkerRegistrar worker_registrar, WorkerRevoker worker_revoker)
    : policy_(policy), context_updater_(std::move(context_updater)),
      worker_registrar_(std::move(worker_registrar)), worker_revoker_(std::move(worker_revoker))
{
}

ServiceDescriptor BrokerService::Descriptor() const noexcept
{
    return {proto::broker::kServiceId, proto::broker::kServiceName,
            "Service discovery, capability enforcement, and audit broker", true, kBrokerMethods};
}

void BrokerService::HandleCall(const ServiceCallContext &ctx)
{
    using Method = proto::broker::Method;
    static constexpr std::array<std::pair<Method, MethodHandler>, 6> kHandlers = {{
        {Method::ListServices, &BrokerService::HandleListServices},
        {Method::DescribeService, &BrokerService::HandleDescribeService},
        {Method::GetAuditLog, &BrokerService::HandleGetAuditLog},
        {Method::RegisterClientContext, &BrokerService::HandleRegisterContext},
        {Method::RegisterWorkerIdentity, &BrokerService::HandleRegisterWorker},
        {Method::RevokeWorkerIdentity, &BrokerService::HandleRevokeWorker},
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

void BrokerService::HandleListServices(const ServiceCallContext &ctx)
{
    proto::broker::ListServicesReply reply;
    for (const auto &svc : policy_.AllServices()) {
        reply.services.push_back({static_cast<std::uint32_t>(svc.id), std::string(svc.name),
                                  std::string(svc.summary), svc.implemented,
                                  static_cast<std::uint32_t>(svc.methods.size())});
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
    reply.name = std::string(svc->name);
    reply.summary = std::string(svc->summary);
    reply.implemented = svc->implemented;

    for (const auto &method : svc->methods) {
        reply.methods.push_back(
            {method.method_id, std::string(method.name), std::string(method.capability),
             std::string(RiskLevelName(method.risk)), std::string(CallModeName(method.mode)),
             std::string(method.input_schema), std::string(method.output_schema),
             std::string(method.summary)});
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

} // namespace prism::svc
