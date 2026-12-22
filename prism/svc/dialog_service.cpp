#include "broker_service.hpp"

#include "prism/protocols/dialog.hpp"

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

constexpr std::size_t kMaxFields = 8U;
constexpr std::size_t kMaxActions = 4U;
constexpr std::size_t kMaxPendingPerClient = 4U;

constexpr std::array<MethodDescriptor, 5> kDialogMethods = {{
    {static_cast<std::uint32_t>(proto::dialog::Method::Show), "dialog.show", PRISM_SVC_CAP_DIALOG,
     RiskLevel::Low, CallMode::Unary,
     "{\"parent_window\":\"string\",\"tone\":\"uint8\",\"title\":\"string\","
     "\"message\":\"string\",\"fields\":[],\"actions\":[]}",
     "{\"dismissed\":\"bool\",\"action_id\":\"string\",\"field_values\":{},"
     "\"checkbox_values\":{}}",
     "Present a system modal dialog and return the chosen action and field values"},
    {static_cast<std::uint32_t>(proto::dialog::Method::Cancel), "dialog.cancel",
     PRISM_SVC_CAP_DIALOG, RiskLevel::Low, CallMode::Unary, "{\"request_id\":\"uint64\"}",
     "{\"cancelled\":\"bool\"}", "Cancel an in-flight system modal dialog request"},
    {static_cast<std::uint32_t>(proto::dialog::Method::RegisterProvider),
     "dialog.register_provider", PRISM_SVC_CAP_DIALOG_PROVIDER, RiskLevel::Low, CallMode::Unary,
     "{\"provider_name\":\"string\",\"version\":\"string\"}", "{\"registered\":\"bool\"}",
     "Register the trusted resident prism-portal UI daemon as active dialog provider"},
    {static_cast<std::uint32_t>(proto::dialog::Method::Complete), "dialog.complete",
     PRISM_SVC_CAP_DIALOG_PROVIDER, RiskLevel::Low, CallMode::Unary,
     "{\"dispatch_id\":\"uint64\",\"dismissed\":\"bool\",\"action_id\":\"string\"}",
     "{\"recorded\":\"bool\"}", "Complete a dispatched system modal dialog request"},
    {static_cast<std::uint32_t>(proto::dialog::Topic::Requests), "dialog.requests",
     PRISM_SVC_CAP_DIALOG_PROVIDER, RiskLevel::Low, CallMode::EventTopic, "{}",
     "{\"kind\":\"string\",\"dispatch_id\":\"uint64\"}",
     "Receive show/cancel dispatch events for the trusted system dialog portal"},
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

bool ValidFields(std::span<const proto::dialog::DialogField> fields)
{
    if (fields.size() > kMaxFields) {
        return false;
    }

    std::set<std::string_view> seen;
    for (const auto &field : fields) {
        if (!ValidIdentifier(field.id) || !seen.insert(field.id).second) {
            return false;
        }
        if (field.kind > static_cast<std::uint8_t>(proto::dialog::FieldKind::Checkbox)) {
            return false;
        }
        if (field.label.size() > 120U || field.placeholder.size() > 160U ||
            field.initial_value.size() > 512U) {
            return false;
        }
    }
    return true;
}

bool ValidActions(std::span<const proto::dialog::DialogAction> actions)
{
    if (actions.size() > kMaxActions) {
        return false;
    }

    std::set<std::string_view> seen;
    for (const auto &action : actions) {
        if (!ValidIdentifier(action.id) || !seen.insert(action.id).second) {
            return false;
        }
        if (action.label.empty() || action.label.size() > 48U) {
            return false;
        }
        if (action.role > static_cast<std::uint8_t>(proto::dialog::ActionRole::Destructive)) {
            return false;
        }
    }
    return true;
}

bool ValidShowRequest(const proto::dialog::Show &req)
{
    if (req.tone > static_cast<std::uint8_t>(proto::dialog::Tone::Danger)) {
        return false;
    }
    if (req.title.empty() || req.title.size() > 160U || req.message.size() > 1024U ||
        req.detail.size() > 1024U || req.parent_window.size() > 256U || req.icon.size() > 64U) {
        return false;
    }
    if (!req.icon.empty() && !ValidIdentifier(req.icon)) {
        return false;
    }
    return ValidFields(req.fields) && ValidActions(req.actions);
}

void NormalizeActions(std::vector<proto::dialog::DialogAction> &actions)
{
    if (!actions.empty()) {
        return;
    }

    proto::dialog::DialogAction ok;
    ok.id = "ok";
    ok.label = "OK";
    ok.role = static_cast<std::uint8_t>(proto::dialog::ActionRole::Primary);
    ok.is_default = true;
    ok.is_cancel = true;
    actions.push_back(std::move(ok));
}

class DialogService final : public IServiceModule {
public:
    explicit DialogService(BrokerPolicyEngine &policy) : policy_(policy)
    {
    }

    ServiceDescriptor Descriptor() const noexcept override
    {
        return {proto::dialog::kServiceId, proto::dialog::kServiceName,
                "System-level modal dialog broker", true, kDialogMethods};
    }

    void HandleCall(const ServiceCallContext &ctx) override
    {
        using Method = proto::dialog::Method;
        static constexpr std::array<std::pair<Method, MethodHandler>, 4> kHandlers = {{
            {Method::Show, &DialogService::HandleShow},
            {Method::Cancel, &DialogService::HandleCancelRequest},
            {Method::RegisterProvider, &DialogService::HandleRegisterProvider},
            {Method::Complete, &DialogService::HandleComplete},
        }};

        const auto method = static_cast<Method>(ctx.method_id);
        for (const auto &[key, handler] : kHandlers) {
            if (key == method) {
                (this->*handler)(ctx);
                return;
            }
        }

        ctx.ReplyError(Status::NotFound, "Unknown dialog method");
    }

    Status HandleSubscribe(const ServiceSubscribeContext &ctx) override
    {
        if (ctx.topic_id != static_cast<std::uint32_t>(proto::dialog::Topic::Requests)) {
            return Status::NotFound;
        }
        if (provider_client_id_ != 0U && provider_client_id_ != ctx.client_id) {
            return Status::Busy;
        }

        provider_client_id_ = ctx.client_id;
        provider_sub_id_ = ctx.sub_id;
        provider_responder_ = ctx.responder;
        return Status::Ok;
    }

    void HandleUnsubscribe(ClientId client_id, std::uint64_t sub_id) override
    {
        if (client_id == provider_client_id_ && sub_id == provider_sub_id_) {
            provider_sub_id_ = 0U;
            FailAllPending("System dialog portal unsubscribed");
        }
    }

    void HandleCancel(ClientId client_id, std::uint64_t req_id) override
    {
        CancelPendingByCallerReq(client_id, req_id, false);
    }

    void OnClientDisconnected(ClientId client_id) override
    {
        if (client_id == provider_client_id_) {
            provider_client_id_ = 0U;
            provider_sub_id_ = 0U;
            provider_responder_ = nullptr;
            FailAllPending("System dialog portal disconnected");
            return;
        }

        std::vector<std::uint64_t> orphaned;
        for (const auto &[dispatch_id, pending] : pending_) {
            if (pending.caller_client_id == client_id) {
                orphaned.push_back(dispatch_id);
            }
        }
        for (const std::uint64_t dispatch_id : orphaned) {
            NotifyProviderCancel(dispatch_id);
            pending_.erase(dispatch_id);
        }
    }

private:
    using MethodHandler = void (DialogService::*)(const ServiceCallContext &);

    struct PendingRequest {
        std::uint64_t dispatch_id{0};
        ClientId caller_client_id{0};
        std::uint64_t caller_req_id{0};
        PeerIdentity caller_peer;
        std::string parent_window;
        std::set<std::string> allowed_actions;
        std::set<std::string> allowed_text_fields;
        std::set<std::string> allowed_checkbox_fields;
        ServiceResponder *responder{nullptr};
    };

    struct PendingQuotaCheck {
        std::size_t client_count{0};
        bool parent_busy{false};
    };

    bool ProviderReady() const noexcept
    {
        return provider_client_id_ != 0U && provider_sub_id_ != 0U &&
               provider_responder_ != nullptr;
    }

    PendingQuotaCheck CheckPendingQuota(ClientId client_id,
                                        std::string_view parent_window) const noexcept
    {
        PendingQuotaCheck check;
        for (const auto &[id, item] : pending_) {
            (void)id;
            if (item.caller_client_id == client_id) {
                ++check.client_count;
            }
            if (!parent_window.empty() && item.parent_window == parent_window) {
                check.parent_busy = true;
            }
        }
        return check;
    }

    void NotifyProviderCancel(std::uint64_t dispatch_id)
    {
        if (!ProviderReady()) {
            return;
        }

        proto::dialog::DispatchEvent ev;
        ev.kind = "cancel";
        ev.dispatch_id = dispatch_id;
        provider_responder_->EmitEvent(
            provider_client_id_, provider_sub_id_, proto::dialog::kServiceId,
            static_cast<std::uint32_t>(proto::dialog::Topic::Requests), proto::EncodeDto(ev));
    }

    void FailAllPending(std::string_view reason)
    {
        auto stale = std::move(pending_);
        pending_.clear();
        for (const auto &[dispatch_id, item] : stale) {
            (void)dispatch_id;
            if (item.responder) {
                const proto::ErrorDetail err{std::string(reason)};
                item.responder->Reply(item.caller_client_id, item.caller_req_id,
                                      proto::dialog::kServiceId,
                                      static_cast<std::uint32_t>(proto::dialog::Method::Show),
                                      Status::Unavailable, proto::EncodeDto(err));
            }
        }
    }

    bool CancelPendingByCallerReq(ClientId client_id, std::uint64_t req_id, bool reply_to_show)
    {
        for (auto it = pending_.begin(); it != pending_.end(); ++it) {
            if (it->second.caller_client_id == client_id && it->second.caller_req_id == req_id) {
                const PendingRequest item = std::move(it->second);
                pending_.erase(it);
                NotifyProviderCancel(item.dispatch_id);
                if (reply_to_show && item.responder) {
                    const proto::ErrorDetail err{"Dialog request cancelled"};
                    item.responder->Reply(item.caller_client_id, item.caller_req_id,
                                          proto::dialog::kServiceId,
                                          static_cast<std::uint32_t>(proto::dialog::Method::Show),
                                          Status::Cancelled, proto::EncodeDto(err));
                }
                return true;
            }
        }
        return false;
    }

    void HandleRegisterProvider(const ServiceCallContext &ctx)
    {
        proto::dialog::RegisterProvider req;
        if (!proto::DecodeDto(ctx.payload, req)) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid dialog.register_provider payload");
            return;
        }

        if (provider_client_id_ != 0U && provider_client_id_ != ctx.client_id) {
            ctx.ReplyError(Status::Busy, "Another dialog provider is already registered");
            return;
        }

        provider_client_id_ = ctx.client_id;
        provider_responder_ = ctx.responder;
        policy_.RecordAudit(*ctx.peer, proto::dialog::kServiceId,
                            static_cast<std::uint32_t>(proto::dialog::Method::RegisterProvider),
                            Status::Ok, "registered dialog provider: " + req.provider_name);
        ctx.ReplyDto(proto::dialog::RegisterProviderReply{true});
    }

    void HandleShow(const ServiceCallContext &ctx)
    {
        proto::dialog::Show req;
        if (!proto::DecodeDto(ctx.payload, req) || !ValidShowRequest(req)) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid dialog.show request");
            return;
        }

        if (req.parent_window.empty() && !HasCapability(*ctx.peer, PRISM_SVC_CAP_DIALOG_SYSTEM)) {
            ctx.ReplyError(Status::PermissionDenied,
                           "System-wide modal without parent_window requires dialog.system");
            return;
        }

        if (!ProviderReady()) {
            ctx.ReplyError(Status::Unavailable, "System dialog portal service is not running");
            return;
        }

        const PendingQuotaCheck quota = CheckPendingQuota(ctx.client_id, req.parent_window);
        if (quota.parent_busy) {
            ctx.ReplyError(Status::Busy, "A modal dialog is already open for this window");
            return;
        }
        if (quota.client_count >= kMaxPendingPerClient) {
            ctx.ReplyError(Status::Busy, "Too many concurrent dialog requests");
            return;
        }

        NormalizeActions(req.actions);

        PendingRequest pending;
        pending.dispatch_id = next_dispatch_id_++;
        pending.caller_client_id = ctx.client_id;
        pending.caller_req_id = ctx.req_id;
        pending.caller_peer = *ctx.peer;
        pending.parent_window = req.parent_window;
        pending.responder = ctx.responder;
        for (const auto &action : req.actions) {
            pending.allowed_actions.insert(action.id);
        }
        for (const auto &field : req.fields) {
            if (field.kind == static_cast<std::uint8_t>(proto::dialog::FieldKind::Checkbox)) {
                pending.allowed_checkbox_fields.insert(field.id);
            } else {
                pending.allowed_text_fields.insert(field.id);
            }
        }

        proto::dialog::DispatchEvent ev;
        ev.kind = "show";
        ev.dispatch_id = pending.dispatch_id;
        ev.caller_app_id = ctx.peer->app_id;
        ev.request = std::move(req);

        pending_.emplace(pending.dispatch_id, std::move(pending));
        provider_responder_->EmitEvent(
            provider_client_id_, provider_sub_id_, proto::dialog::kServiceId,
            static_cast<std::uint32_t>(proto::dialog::Topic::Requests), proto::EncodeDto(ev));
    }

    void HandleCancelRequest(const ServiceCallContext &ctx)
    {
        proto::dialog::Cancel req;
        if (!proto::DecodeDto(ctx.payload, req) || req.request_id == 0U) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid dialog.cancel request");
            return;
        }

        const bool cancelled = CancelPendingByCallerReq(ctx.client_id, req.request_id, true);
        ctx.ReplyDto(proto::dialog::CancelReply{cancelled});
    }

    void HandleComplete(const ServiceCallContext &ctx)
    {
        if (ctx.client_id != provider_client_id_) {
            ctx.ReplyError(Status::PermissionDenied, "Caller is not the registered dialog portal");
            return;
        }

        proto::dialog::Complete req;
        if (!proto::DecodeDto(ctx.payload, req) || req.dispatch_id == 0U) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid dialog.complete payload");
            return;
        }

        const auto it = pending_.find(req.dispatch_id);
        if (it == pending_.end()) {
            ctx.ReplyDto(proto::dialog::CompleteReply{false});
            return;
        }

        const PendingRequest pending = std::move(it->second);
        pending_.erase(it);

        proto::dialog::ShowReply caller_reply;
        caller_reply.dismissed = req.dismissed;
        if (!req.dismissed) {
            if (pending.allowed_actions.contains(req.action_id)) {
                caller_reply.action_id = req.action_id;
            } else {
                caller_reply.dismissed = true;
            }
        }

        for (const auto &[key, value] : req.field_values) {
            if (pending.allowed_text_fields.contains(key)) {
                caller_reply.field_values.emplace(key, value);
            }
        }
        for (const auto &[key, value] : req.checkbox_values) {
            if (pending.allowed_checkbox_fields.contains(key)) {
                caller_reply.checkbox_values.emplace(key, value);
            }
        }

        const std::string detail = caller_reply.dismissed
                                       ? std::string("dialog dismissed")
                                       : ("dialog action: " + caller_reply.action_id);
        policy_.RecordAudit(pending.caller_peer, proto::dialog::kServiceId,
                            static_cast<std::uint32_t>(proto::dialog::Method::Show), Status::Ok,
                            detail);

        pending.responder->Reply(pending.caller_client_id, pending.caller_req_id,
                                 proto::dialog::kServiceId,
                                 static_cast<std::uint32_t>(proto::dialog::Method::Show),
                                 Status::Ok, proto::EncodeDto(caller_reply));
        ctx.ReplyDto(proto::dialog::CompleteReply{true});
    }

    BrokerPolicyEngine &policy_;
    ClientId provider_client_id_{0};
    std::uint64_t provider_sub_id_{0};
    ServiceResponder *provider_responder_{nullptr};
    std::uint64_t next_dispatch_id_{1};
    std::unordered_map<std::uint64_t, PendingRequest> pending_;
};

} // namespace

std::unique_ptr<IServiceModule> CreateDialogService(BrokerPolicyEngine &policy)
{
    return std::make_unique<DialogService>(policy);
}

} // namespace prism::svc
