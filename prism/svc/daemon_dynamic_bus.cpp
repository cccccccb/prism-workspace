#include "daemon_server.hpp"

#include <algorithm>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace prism::svc {

namespace {

constexpr std::size_t kMaxServiceNameLen = 96U;
constexpr std::size_t kMaxSummaryLen = 256U;
constexpr std::size_t kMaxMethodsPerService = 64U;
constexpr std::size_t kMaxWireNameLen = 96U;
constexpr std::size_t kMaxCapNameLen = 96U;
constexpr std::size_t kMaxSchemaLen = 16384U;

bool IsLowerIdentSegment(std::string_view seg) noexcept
{
    if (seg.empty()) {
        return false;
    }
    const unsigned char first = static_cast<unsigned char>(seg.front());
    if (first < 'a' || first > 'z') {
        return false;
    }
    return std::all_of(seg.begin(), seg.end(), [](unsigned char ch) {
        return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_';
    });
}

bool ValidServiceName(std::string_view name) noexcept
{
    if (name.empty() || name.size() > kMaxServiceNameLen) {
        return false;
    }

    std::size_t pos = 0;
    std::size_t segments = 0;
    while (pos <= name.size()) {
        const std::size_t dot = name.find('.', pos);
        const std::string_view seg =
            dot == std::string_view::npos ? name.substr(pos) : name.substr(pos, dot - pos);
        if (!IsLowerIdentSegment(seg)) {
            return false;
        }
        ++segments;
        if (dot == std::string_view::npos) {
            break;
        }
        pos = dot + 1U;
    }
    return segments >= 2U;
}

bool HasPeerCapability(const PeerIdentity &peer, std::string_view cap) noexcept
{
    if (peer.privileged) {
        return true;
    }
    return std::any_of(peer.capabilities.begin(), peer.capabilities.end(),
                       [cap](const std::string &owned) { return owned == cap; });
}

bool BuildOwnedDescriptor(const proto::broker::RegisterService &req, OwnedServiceDescriptor &out,
                          std::string &out_error)
{
    if (!ValidServiceName(req.name)) {
        out_error = "Invalid service name (must be lowercase dot-separated segments)";
        return false;
    }
    if (req.summary.empty() || req.summary.size() > kMaxSummaryLen) {
        out_error = "Service summary is required (1..256 chars)";
        return false;
    }
    if (req.methods.empty() || req.methods.size() > kMaxMethodsPerService) {
        out_error = "Service must declare between 1 and 64 methods/topics";
        return false;
    }

    out.id = ServiceIdFromName(req.name);
    out.name = req.name;
    out.summary = req.summary;
    out.implemented = true;
    out.methods.clear();
    out.methods.reserve(req.methods.size());

    std::set<std::uint32_t> method_ids;
    std::set<std::uint32_t> topic_ids;
    std::set<std::string_view> wire_names;

    for (const auto &spec : req.methods) {
        if (spec.method_id == 0U || spec.name.empty() || spec.name.size() > kMaxWireNameLen ||
            spec.capability.size() > kMaxCapNameLen || spec.summary.empty() ||
            spec.summary.size() > kMaxSummaryLen || spec.input_schema.size() > kMaxSchemaLen ||
            spec.output_schema.size() > kMaxSchemaLen) {
            out_error = "Invalid method/topic metadata in register_service";
            return false;
        }

        const auto risk = ParseRiskLevel(spec.risk);
        const auto mode = ParseCallMode(spec.mode);
        if (!risk || !mode) {
            out_error = "Invalid risk or mode value in method '" + spec.name + "'";
            return false;
        }

        if (!wire_names.insert(spec.name).second) {
            out_error = "Duplicate wire name '" + spec.name + "'";
            return false;
        }

        auto &id_set = (*mode == CallMode::EventTopic) ? topic_ids : method_ids;
        if (!id_set.insert(spec.method_id).second) {
            out_error = "Duplicate numeric id in method/topic '" + spec.name + "'";
            return false;
        }

        out.methods.push_back(OwnedMethodDescriptor{
            spec.method_id, spec.name, spec.capability, *risk, *mode,
            spec.input_schema.empty() ? std::string("{}") : spec.input_schema,
            spec.output_schema.empty() ? std::string("{}") : spec.output_schema, spec.summary});
    }

    return true;
}

} // namespace

bool PrismDaemon::SendFrameToClient(ClientId client_id, const Frame &frame)
{
    const auto it = clients_.find(client_id);
    if (it == clients_.end()) {
        return false;
    }

    auto &session = *it->second;
    if (!session.conn->QueueFrame(frame) || !session.conn->FlushWrites()) {
        RemoveClient(client_id);
        return false;
    }

    UpdateClientEpoll(session);
    return true;
}

void PrismDaemon::RemoveCallerSubscription(ClientId caller_id, std::uint64_t caller_sub_id)
{
    const auto it = clients_.find(caller_id);
    if (it != clients_.end()) {
        it->second->subscriptions.erase(caller_sub_id);
    }
}

void PrismDaemon::HandleReplyFrame(ClientSession &session, const Frame &frame)
{
    const auto it = dynamic_proxies_.find(frame.header.service_id);
    if (it == dynamic_proxies_.end() || !it->second ||
        it->second->ProviderClientId() != session.id) {
        policy_.RecordAudit(session.peer, static_cast<ServiceId>(frame.header.service_id),
                            frame.header.method_id, Status::PermissionDenied,
                            "Dropped unauthorized Reply frame from non-owner client");
        return;
    }

    (void)it->second->OnProviderReply(frame);
}

void PrismDaemon::HandleEventFrame(ClientSession &session, const Frame &frame)
{
    const auto it = dynamic_proxies_.find(frame.header.service_id);
    if (it == dynamic_proxies_.end() || !it->second ||
        it->second->ProviderClientId() != session.id) {
        policy_.RecordAudit(session.peer, static_cast<ServiceId>(frame.header.service_id),
                            frame.header.method_id, Status::PermissionDenied,
                            "Dropped unauthorized Event frame from non-owner client");
        return;
    }

    (void)it->second->OnProviderEvent(frame);
}

DynamicRegisterResult PrismDaemon::RegisterDynamicService(ClientId id,
                                                          const proto::broker::RegisterService &req)
{
    const auto client_it = clients_.find(id);
    if (client_it == clients_.end()) {
        return {Status::PermissionDenied, kInvalidServiceId, "Unknown client connection"};
    }

    const ClientSession &session = *client_it->second;

    OwnedServiceDescriptor desc;
    std::string validation_err;
    if (!BuildOwnedDescriptor(req, desc, validation_err)) {
        return {Status::InvalidArgument, kInvalidServiceId, std::move(validation_err)};
    }

    // Namespace authorization policy:
    // 1. prism.* is reserved for trusted system daemons (TrustedAuthority / TrustedPortal)
    //    holding authoritative PRISM_SVC_CAP_SERVICE_REGISTER_SYSTEM.
    // 2. app.<caller_app_id>.* is allowed for bound apps holding PRISM_SVC_CAP_SERVICE_PROVIDE.
    // 3. Any other top-level namespace is denied.
    if (desc.name.starts_with("prism.")) {
        const bool is_trusted_daemon = session.trust_tier == PeerTrustTier::TrustedAuthority ||
                                       session.trust_tier == PeerTrustTier::TrustedPortal;
        const bool dev_privileged = !config_.strict_authority_mode && session.peer.privileged;
        const bool allowed =
            (is_trusted_daemon &&
             HasPeerCapability(session.peer, PRISM_SVC_CAP_SERVICE_REGISTER_SYSTEM)) ||
            dev_privileged;
        if (!allowed) {
            policy_.RecordAudit(session.peer, desc.id, 0U, Status::PermissionDenied,
                                "Denied registration of reserved system namespace '" + desc.name +
                                    "'");
            return {Status::PermissionDenied, kInvalidServiceId,
                    "Reserved 'prism.*' namespace requires trusted system daemon authority"};
        }
    } else if (desc.name.starts_with("app.")) {
        if (session.peer.app_id.empty()) {
            return {Status::PermissionDenied, kInvalidServiceId,
                    "Registering 'app.*' service requires a bound app_id"};
        }
        const std::string required_prefix = "app." + session.peer.app_id + ".";
        if (!desc.name.starts_with(required_prefix)) {
            policy_.RecordAudit(session.peer, desc.id, 0U, Status::PermissionDenied,
                                "Denied cross-app namespace registration '" + desc.name +
                                    "' for app '" + session.peer.app_id + "'");
            return {Status::PermissionDenied, kInvalidServiceId,
                    "App service name must start with '" + required_prefix + "'"};
        }
        if (!HasPeerCapability(session.peer, PRISM_SVC_CAP_SERVICE_PROVIDE)) {
            policy_.RecordAudit(session.peer, desc.id, 0U, Status::PermissionDenied,
                                "Missing capability 'service.provide' for '" + desc.name + "'");
            return {Status::PermissionDenied, kInvalidServiceId,
                    "Missing required capability 'service.provide'"};
        }
    } else {
        return {Status::PermissionDenied, kInvalidServiceId,
                "Dynamic service name must start with 'prism.' or 'app.<app_id>.'"};
    }

    const auto raw_id = static_cast<std::uint32_t>(desc.id);
    if (modules_.contains(raw_id) || policy_.FindService(desc.id) != nullptr) {
        return {Status::Busy, kInvalidServiceId,
                "Service '" + desc.name + "' is already registered"};
    }

    std::string policy_err;
    if (!policy_.RegisterOwnedService(desc, &policy_err)) {
        return {Status::Busy, kInvalidServiceId, std::move(policy_err)};
    }

    const ServiceId registered_id = desc.id;
    const std::string svc_name = desc.name;
    const std::string svc_summary = desc.summary;

    auto proxy = std::make_unique<RemoteProxyModule>(std::move(desc), id, *this, *this);
    RemoteProxyModule *proxy_ptr = proxy.get();
    modules_.emplace(raw_id, std::move(proxy));
    dynamic_proxies_.emplace(raw_id, proxy_ptr);

    policy_.RecordAudit(session.peer, registered_id, 0U, Status::Ok,
                        "registered dynamic service '" + svc_name + "'");
    if (broker_service_) {
        broker_service_->NotifyServiceChanged(registered_id, svc_name, true, svc_summary);
    }

    return {Status::Ok, registered_id, {}};
}

Status PrismDaemon::UnregisterDynamicService(ClientId id, ServiceId service_id,
                                             bool &out_unregistered)
{
    out_unregistered = false;
    const auto raw_id = static_cast<std::uint32_t>(service_id);
    const auto proxy_it = dynamic_proxies_.find(raw_id);
    if (proxy_it == dynamic_proxies_.end() || !proxy_it->second) {
        return Status::Ok;
    }

    if (proxy_it->second->ProviderClientId() != id) {
        return Status::PermissionDenied;
    }

    RemoteProxyModule *proxy = proxy_it->second;
    const std::string svc_name = proxy->OwnedDescriptor().name;
    const std::string svc_summary = proxy->OwnedDescriptor().summary;

    dynamic_proxies_.erase(proxy_it);
    policy_.UnregisterService(service_id);
    proxy->FailAllPending("Service provider unregistered");
    modules_.erase(raw_id);

    if (const auto client_it = clients_.find(id); client_it != clients_.end()) {
        policy_.RecordAudit(client_it->second->peer, service_id, 0U, Status::Ok,
                            "unregistered dynamic service '" + svc_name + "'");
    }
    if (broker_service_) {
        broker_service_->NotifyServiceChanged(service_id, svc_name, false, svc_summary);
    }

    out_unregistered = true;
    return Status::Ok;
}

void PrismDaemon::UnregisterDynamicServicesForClient(ClientId id)
{
    std::vector<ServiceId> owned;
    for (const auto &[raw_id, proxy] : dynamic_proxies_) {
        if (proxy && proxy->ProviderClientId() == id) {
            owned.push_back(static_cast<ServiceId>(raw_id));
        }
    }

    for (const ServiceId svc_id : owned) {
        const auto raw_id = static_cast<std::uint32_t>(svc_id);
        const auto proxy_it = dynamic_proxies_.find(raw_id);
        if (proxy_it == dynamic_proxies_.end() || !proxy_it->second) {
            continue;
        }

        RemoteProxyModule *proxy = proxy_it->second;
        const std::string svc_name = proxy->OwnedDescriptor().name;
        const std::string svc_summary = proxy->OwnedDescriptor().summary;

        dynamic_proxies_.erase(proxy_it);
        policy_.UnregisterService(svc_id);
        proxy->FailAllPending("Service provider disconnected");
        modules_.erase(raw_id);

        if (broker_service_) {
            broker_service_->NotifyServiceChanged(svc_id, svc_name, false, svc_summary);
        }
    }
}

bool PrismDaemon::ForwardToDynamicService(const ServiceCallContext &caller_ctx,
                                          ServiceId target_service, std::uint32_t target_method,
                                          std::span<const std::uint8_t> target_payload)
{
    const auto it = dynamic_proxies_.find(static_cast<std::uint32_t>(target_service));
    if (it == dynamic_proxies_.end() || !it->second) {
        return false;
    }
    return it->second->ForwardCall(caller_ctx, target_method, target_payload);
}

} // namespace prism::svc
