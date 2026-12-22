#include "broker_service.hpp"

#include "prism/protocols/notify.hpp"

#include <algorithm>
#include <array>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace prism::svc {

namespace {

constexpr std::size_t kMaxActions = 2U;
constexpr std::size_t kMaxActivePerClient = 8U;
constexpr std::uint32_t kMaxTimeoutMs = 60000U;

constexpr std::array<MethodDescriptor, 6> kNotifyMethods = {{
    {static_cast<std::uint32_t>(proto::notify::Method::Send), "notify.send", PRISM_SVC_CAP_NOTIFY,
     RiskLevel::Low, CallMode::Unary,
     "{\"scope\":\"uint8\",\"tone\":\"uint8\",\"parent_window\":\"string\",\"title\":\"string\","
     "\"message\":\"string\",\"timeout_ms\":\"uint32\",\"actions\":[]}",
     "{\"notification_id\":\"uint64\"}",
     "Send a non-focus-stealing window toast or desktop notification"},
    {static_cast<std::uint32_t>(proto::notify::Method::Close), "notify.close", PRISM_SVC_CAP_NOTIFY,
     RiskLevel::Low, CallMode::Unary, "{\"notification_id\":\"uint64\"}", "{\"closed\":\"bool\"}",
     "Dismiss an active notification owned by this client"},
    {static_cast<std::uint32_t>(proto::notify::Method::RegisterProvider),
     "notify.register_provider", PRISM_SVC_CAP_NOTIFY_PROVIDER, RiskLevel::Low, CallMode::Unary,
     "{\"provider_name\":\"string\",\"version\":\"string\"}", "{\"registered\":\"bool\"}",
     "Register the trusted resident prism-portal UI daemon as active notification provider"},
    {static_cast<std::uint32_t>(proto::notify::Method::ReportEvent), "notify.report_event",
     PRISM_SVC_CAP_NOTIFY_PROVIDER, RiskLevel::Low, CallMode::Unary,
     "{\"notification_id\":\"uint64\",\"kind\":\"string\",\"action_id\":\"string\"}",
     "{\"recorded\":\"bool\"}",
     "Report notification action click or dismissal from prism-portal back to caller"},
    {static_cast<std::uint32_t>(proto::notify::Topic::Requests), "notify.requests",
     PRISM_SVC_CAP_NOTIFY_PROVIDER, RiskLevel::Low, CallMode::EventTopic, "{}",
     "{\"kind\":\"string\",\"notification_id\":\"uint64\"}",
     "Receive send/close notification dispatch events for the trusted portal"},
    {static_cast<std::uint32_t>(proto::notify::Topic::Events), "notify.events",
     PRISM_SVC_CAP_NOTIFY, RiskLevel::Low, CallMode::EventTopic, "{}",
     "{\"kind\":\"string\",\"notification_id\":\"uint64\",\"action_id\":\"string\"}",
     "Receive action_invoked and closed events for notifications sent by this client"},
}};

bool HasCapability(const PeerIdentity &peer, std::string_view cap) noexcept
{
    if (peer.privileged) {
        return true;
    }
    return std::any_of(peer.capabilities.begin(), peer.capabilities.end(),
                       [cap](const std::string &owned) { return owned == cap; });
}

bool ValidIdentifier(std::string_view value) noexcept
{
    if (value.empty() || value.size() > 64U) {
        return false;
    }
    return std::all_of(value.begin(), value.end(), [](unsigned char ch) {
        return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
               ch == '_' || ch == '-' || ch == '.';
    });
}

bool ValidActions(std::span<const proto::notify::NotifyAction> actions)
{
    if (actions.size() > kMaxActions) {
        return false;
    }

    std::set<std::string_view> seen;
    for (const auto &action : actions) {
        if (!ValidIdentifier(action.id) || !seen.insert(action.id).second) {
            return false;
        }
        if (action.label.empty() || action.label.size() > 32U) {
            return false;
        }
    }
    return true;
}

bool ValidSendRequest(const proto::notify::Send &req)
{
    if (req.scope > static_cast<std::uint8_t>(proto::notify::Scope::Desktop)) {
        return false;
    }
    if (req.tone > static_cast<std::uint8_t>(proto::notify::Tone::Error)) {
        return false;
    }
    if (req.title.empty() || req.title.size() > 140U || req.message.size() > 480U ||
        req.parent_window.size() > 256U || req.icon.size() > 64U || req.replace_key.size() > 96U) {
        return false;
    }
    if (!req.icon.empty() && !ValidIdentifier(req.icon)) {
        return false;
    }
    if (req.scope == static_cast<std::uint8_t>(proto::notify::Scope::Window) &&
        req.parent_window.empty()) {
        return false;
    }
    return ValidActions(req.actions);
}

bool RequiresSystemCapability(const proto::notify::Send &req) noexcept
{
    const auto scope = static_cast<proto::notify::Scope>(req.scope);
    const auto tone = static_cast<proto::notify::Tone>(req.tone);
    return req.timeout_ms == 0U && scope == proto::notify::Scope::Desktop &&
           (tone == proto::notify::Tone::Warning || tone == proto::notify::Tone::Error);
}

class NotifyService final : public IServiceModule {
public:
    explicit NotifyService(BrokerPolicyEngine &policy) : policy_(policy)
    {
    }

    ServiceDescriptor Descriptor() const noexcept override
    {
        return {proto::notify::kServiceId, proto::notify::kServiceName,
                "System-level toast and desktop notification broker", true, kNotifyMethods};
    }

    void HandleCall(const ServiceCallContext &ctx) override
    {
        using Method = proto::notify::Method;
        static constexpr std::array<std::pair<Method, MethodHandler>, 4> kHandlers = {{
            {Method::Send, &NotifyService::HandleSend},
            {Method::Close, &NotifyService::HandleClose},
            {Method::RegisterProvider, &NotifyService::HandleRegisterProvider},
            {Method::ReportEvent, &NotifyService::HandleReportEvent},
        }};

        const auto method = static_cast<Method>(ctx.method_id);
        for (const auto &[key, handler] : kHandlers) {
            if (key == method) {
                (this->*handler)(ctx);
                return;
            }
        }

        ctx.ReplyError(Status::NotFound, "Unknown notify method");
    }

    Status HandleSubscribe(const ServiceSubscribeContext &ctx) override
    {
        if (ctx.topic_id == static_cast<std::uint32_t>(proto::notify::Topic::Requests)) {
            if (provider_client_id_ != 0U && provider_client_id_ != ctx.client_id) {
                return Status::Busy;
            }
            provider_client_id_ = ctx.client_id;
            provider_sub_id_ = ctx.sub_id;
            provider_responder_ = ctx.responder;
            return Status::Ok;
        }

        if (ctx.topic_id == static_cast<std::uint32_t>(proto::notify::Topic::Events)) {
            client_subs_[ctx.client_id].push_back({ctx.sub_id, ctx.responder});
            return Status::Ok;
        }

        return Status::NotFound;
    }

    void HandleUnsubscribe(ClientId client_id, std::uint64_t sub_id) override
    {
        if (client_id == provider_client_id_ && sub_id == provider_sub_id_) {
            provider_sub_id_ = 0U;
            ClearAllActive();
            return;
        }

        const auto it = client_subs_.find(client_id);
        if (it == client_subs_.end()) {
            return;
        }
        auto &subs = it->second;
        std::erase_if(subs,
                      [sub_id](const ClientSubscription &sub) { return sub.sub_id == sub_id; });
        if (subs.empty()) {
            client_subs_.erase(it);
        }
    }

    void OnClientDisconnected(ClientId client_id) override
    {
        if (client_id == provider_client_id_) {
            provider_client_id_ = 0U;
            provider_sub_id_ = 0U;
            provider_responder_ = nullptr;
            ClearAllActive();
            return;
        }

        client_subs_.erase(client_id);

        std::vector<std::uint64_t> orphaned;
        for (const auto &[id, item] : active_) {
            if (item.caller_client_id == client_id) {
                orphaned.push_back(id);
            }
        }
        for (const std::uint64_t id : orphaned) {
            NotifyProviderClose(id);
            active_.erase(id);
        }
    }

private:
    using MethodHandler = void (NotifyService::*)(const ServiceCallContext &);

    struct ClientSubscription {
        std::uint64_t sub_id{0};
        ServiceResponder *responder{nullptr};
    };

    struct ActiveNotification {
        std::uint64_t id{0};
        ClientId caller_client_id{0};
        std::string replace_key;
        std::set<std::string> allowed_actions;
    };

    struct CallerInspection {
        std::size_t active_count{0};
        std::uint64_t replaceable_id{0};
    };

    bool ProviderReady() const noexcept
    {
        return provider_client_id_ != 0U && provider_sub_id_ != 0U &&
               provider_responder_ != nullptr;
    }

    CallerInspection InspectCallerActive(ClientId client_id,
                                         std::string_view replace_key) const noexcept
    {
        CallerInspection info;
        for (const auto &[id, item] : active_) {
            if (item.caller_client_id != client_id) {
                continue;
            }
            ++info.active_count;
            if (!replace_key.empty() && item.replace_key == replace_key) {
                info.replaceable_id = id;
            }
        }
        return info;
    }

    void NotifyProviderClose(std::uint64_t notification_id)
    {
        if (!ProviderReady()) {
            return;
        }

        proto::notify::DispatchEvent ev;
        ev.kind = "close";
        ev.notification_id = notification_id;
        provider_responder_->EmitEvent(
            provider_client_id_, provider_sub_id_, proto::notify::kServiceId,
            static_cast<std::uint32_t>(proto::notify::Topic::Requests), proto::EncodeDto(ev));
    }

    void EmitClientEvent(ClientId client_id, const proto::notify::ClientEvent &ev)
    {
        const auto it = client_subs_.find(client_id);
        if (it == client_subs_.end()) {
            return;
        }

        const auto encoded = proto::EncodeDto(ev);
        for (const auto &sub : it->second) {
            if (sub.responder) {
                sub.responder->EmitEvent(client_id, sub.sub_id, proto::notify::kServiceId,
                                         static_cast<std::uint32_t>(proto::notify::Topic::Events),
                                         encoded);
            }
        }
    }

    void ClearAllActive()
    {
        auto stale = std::move(active_);
        active_.clear();
        for (const auto &[id, item] : stale) {
            proto::notify::ClientEvent ev;
            ev.kind = "closed";
            ev.notification_id = id;
            ev.close_reason = static_cast<std::uint8_t>(proto::notify::CloseReason::Dismissed);
            EmitClientEvent(item.caller_client_id, ev);
        }
    }

    void HandleRegisterProvider(const ServiceCallContext &ctx)
    {
        proto::notify::RegisterProvider req;
        if (!proto::DecodeDto(ctx.payload, req)) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid notify.register_provider payload");
            return;
        }

        if (provider_client_id_ != 0U && provider_client_id_ != ctx.client_id) {
            ctx.ReplyError(Status::Busy, "Another notification provider is already registered");
            return;
        }

        provider_client_id_ = ctx.client_id;
        provider_responder_ = ctx.responder;
        policy_.RecordAudit(*ctx.peer, proto::notify::kServiceId,
                            static_cast<std::uint32_t>(proto::notify::Method::RegisterProvider),
                            Status::Ok, "registered notify provider: " + req.provider_name);
        ctx.ReplyDto(proto::notify::RegisterProviderReply{true});
    }

    void HandleSend(const ServiceCallContext &ctx)
    {
        proto::notify::Send req;
        if (!proto::DecodeDto(ctx.payload, req) || !ValidSendRequest(req)) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid notify.send request");
            return;
        }

        if (RequiresSystemCapability(req) &&
            !HasCapability(*ctx.peer, PRISM_SVC_CAP_NOTIFY_SYSTEM)) {
            ctx.ReplyError(Status::PermissionDenied,
                           "Sticky warning/error desktop notifications require notify.system");
            return;
        }

        if (!ProviderReady()) {
            ctx.ReplyError(Status::Unavailable, "System notification portal is not running");
            return;
        }

        if (req.timeout_ms > kMaxTimeoutMs) {
            req.timeout_ms = kMaxTimeoutMs;
        }

        const CallerInspection quota = InspectCallerActive(ctx.client_id, req.replace_key);
        if (quota.replaceable_id == 0U && quota.active_count >= kMaxActivePerClient) {
            ctx.ReplyError(Status::Busy, "Too many active notifications for this client");
            return;
        }

        if (quota.replaceable_id != 0U) {
            active_.erase(quota.replaceable_id);
            NotifyProviderClose(quota.replaceable_id);

            proto::notify::ClientEvent replaced;
            replaced.kind = "closed";
            replaced.notification_id = quota.replaceable_id;
            replaced.close_reason = static_cast<std::uint8_t>(proto::notify::CloseReason::Replaced);
            EmitClientEvent(ctx.client_id, replaced);
        }

        ActiveNotification entry;
        entry.id = next_notification_id_++;
        entry.caller_client_id = ctx.client_id;
        entry.replace_key = req.replace_key;
        for (const auto &action : req.actions) {
            entry.allowed_actions.insert(action.id);
        }

        proto::notify::DispatchEvent ev;
        ev.kind = "send";
        ev.notification_id = entry.id;
        ev.caller_app_id = ctx.peer->app_id;
        ev.request = std::move(req);

        const std::uint64_t assigned_id = entry.id;
        active_.emplace(assigned_id, std::move(entry));

        provider_responder_->EmitEvent(
            provider_client_id_, provider_sub_id_, proto::notify::kServiceId,
            static_cast<std::uint32_t>(proto::notify::Topic::Requests), proto::EncodeDto(ev));
        ctx.ReplyDto(proto::notify::SendReply{assigned_id});
    }

    void HandleClose(const ServiceCallContext &ctx)
    {
        proto::notify::Close req;
        if (!proto::DecodeDto(ctx.payload, req) || req.notification_id == 0U) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid notify.close request");
            return;
        }

        const auto it = active_.find(req.notification_id);
        if (it == active_.end() || it->second.caller_client_id != ctx.client_id) {
            ctx.ReplyDto(proto::notify::CloseReply{false});
            return;
        }

        active_.erase(it);
        NotifyProviderClose(req.notification_id);

        proto::notify::ClientEvent closed;
        closed.kind = "closed";
        closed.notification_id = req.notification_id;
        closed.close_reason = static_cast<std::uint8_t>(proto::notify::CloseReason::ClosedByCaller);
        EmitClientEvent(ctx.client_id, closed);

        ctx.ReplyDto(proto::notify::CloseReply{true});
    }

    void HandleReportEvent(const ServiceCallContext &ctx)
    {
        if (ctx.client_id != provider_client_id_) {
            ctx.ReplyError(Status::PermissionDenied, "Caller is not the registered notify portal");
            return;
        }

        proto::notify::ReportEvent req;
        if (!proto::DecodeDto(ctx.payload, req) || req.notification_id == 0U) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid notify.report_event payload");
            return;
        }

        const auto it = active_.find(req.notification_id);
        if (it == active_.end()) {
            ctx.ReplyDto(proto::notify::ReportEventReply{false});
            return;
        }

        const ClientId owner_id = it->second.caller_client_id;
        proto::notify::ClientEvent out;
        out.notification_id = req.notification_id;

        if (req.kind == "action") {
            if (!it->second.allowed_actions.contains(req.action_id)) {
                ctx.ReplyDto(proto::notify::ReportEventReply{false});
                return;
            }
            out.kind = "action";
            out.action_id = req.action_id;
            EmitClientEvent(owner_id, out);
            ctx.ReplyDto(proto::notify::ReportEventReply{true});
            return;
        }

        if (req.kind == "closed") {
            out.kind = "closed";
            out.close_reason = req.close_reason;
            active_.erase(it);
            EmitClientEvent(owner_id, out);
            ctx.ReplyDto(proto::notify::ReportEventReply{true});
            return;
        }

        ctx.ReplyError(Status::InvalidArgument, "Unsupported notify event kind");
    }

    BrokerPolicyEngine &policy_;
    ClientId provider_client_id_{0};
    std::uint64_t provider_sub_id_{0};
    ServiceResponder *provider_responder_{nullptr};
    std::uint64_t next_notification_id_{1};
    std::unordered_map<std::uint64_t, ActiveNotification> active_;
    std::unordered_map<ClientId, std::vector<ClientSubscription>> client_subs_;
};

} // namespace

std::unique_ptr<IServiceModule> CreateNotifyService(BrokerPolicyEngine &policy)
{
    return std::make_unique<NotifyService>(policy);
}

} // namespace prism::svc
