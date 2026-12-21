#include "broker_service.hpp"
#include "session_grants.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <set>
#include <string>
#include <string_view>
#include <unistd.h>
#include <unordered_map>
#include <utility>
#include <vector>

namespace prism::svc {

namespace {

constexpr std::size_t kMaxFilters = 16U;
constexpr std::uint32_t kMaxSelectItems = 64U;
constexpr std::size_t kMaxPendingPerClient = 4U;
constexpr std::size_t kMaxRememberedApps = 128U;

constexpr std::array<MethodDescriptor, 5> kFileChooserMethods = {{
    {static_cast<std::uint32_t>(proto::file_chooser::Method::Open), "file_chooser.open",
     PRISM_SVC_CAP_FILE_CHOOSER, RiskLevel::Low, CallMode::Unary,
     "{\"mode\":\"uint8\",\"parent_window\":\"string\",\"filters\":[]}",
     "{\"accepted\":\"bool\",\"items\":[]}",
     "Open the system file chooser modal and return scoped session grant IDs"},
    {static_cast<std::uint32_t>(proto::file_chooser::Method::Cancel), "file_chooser.cancel",
     PRISM_SVC_CAP_FILE_CHOOSER, RiskLevel::Low, CallMode::Unary, "{\"request_id\":\"uint64\"}",
     "{\"cancelled\":\"bool\"}", "Cancel an in-flight file chooser request for this client"},
    {static_cast<std::uint32_t>(proto::file_chooser::Method::RegisterProvider),
     "file_chooser.register_provider", PRISM_SVC_CAP_FILE_CHOOSER_PROVIDER, RiskLevel::Low,
     CallMode::Unary, "{\"provider_name\":\"string\",\"version\":\"string\"}",
     "{\"registered\":\"bool\"}",
     "Register the trusted resident prism-file-picker UI daemon as active provider"},
    {static_cast<std::uint32_t>(proto::file_chooser::Method::Complete), "file_chooser.complete",
     PRISM_SVC_CAP_FILE_CHOOSER_PROVIDER, RiskLevel::Low, CallMode::Unary,
     "{\"dispatch_id\":\"uint64\",\"accepted\":\"bool\",\"selected_paths\":[]}",
     "{\"recorded\":\"bool\"}",
     "Complete a dispatched file chooser request and mint scoped session grants"},
    {static_cast<std::uint32_t>(proto::file_chooser::Topic::Requests), "file_chooser.requests",
     PRISM_SVC_CAP_FILE_CHOOSER_PROVIDER, RiskLevel::Low, CallMode::EventTopic, "{}",
     "{\"kind\":\"string\",\"dispatch_id\":\"uint64\"}",
     "Receive open/cancel dispatch events for the trusted system file picker"},
}};

bool HasCapability(const PeerIdentity &peer, std::string_view cap) noexcept
{
    if (peer.privileged) {
        return true;
    }
    return std::any_of(peer.capabilities.begin(), peer.capabilities.end(),
                       [cap](const std::string &owned) { return owned == cap; });
}

bool ValidSuggestedName(std::string_view name) noexcept
{
    return name.size() <= 255U && name.find('/') == std::string_view::npos &&
           name.find('\0') == std::string_view::npos && name != "." && name != "..";
}

bool ValidOpenRequest(const proto::file_chooser::Open &req) noexcept
{
    if (req.mode > static_cast<std::uint8_t>(proto::file_chooser::Mode::SelectFolder)) {
        return false;
    }
    if (req.title.size() > 160U || req.accept_label.size() > 64U ||
        req.parent_window.size() > 256U || req.initial_dir_token.size() > 64U ||
        req.filters.size() > kMaxFilters || !ValidSuggestedName(req.suggested_name)) {
        return false;
    }
    return true;
}

class FileChooserService final : public IServiceModule {
public:
    FileChooserService(std::shared_ptr<SessionGrantStore> grants, BrokerPolicyEngine &policy)
        : grants_(std::move(grants)), policy_(policy)
    {
    }

    ServiceDescriptor Descriptor() const noexcept override
    {
        return {proto::file_chooser::kServiceId, proto::file_chooser::kServiceName,
                "System-level sandboxed file chooser dialog broker", true, kFileChooserMethods};
    }

    void HandleCall(const ServiceCallContext &ctx) override
    {
        using Method = proto::file_chooser::Method;
        static constexpr std::array<std::pair<Method, MethodHandler>, 4> kHandlers = {{
            {Method::Open, &FileChooserService::HandleOpen},
            {Method::Cancel, &FileChooserService::HandleCancelRequest},
            {Method::RegisterProvider, &FileChooserService::HandleRegisterProvider},
            {Method::Complete, &FileChooserService::HandleComplete},
        }};

        const auto method = static_cast<Method>(ctx.method_id);
        for (const auto &[key, handler] : kHandlers) {
            if (key == method) {
                (this->*handler)(ctx);
                return;
            }
        }

        ctx.ReplyError(Status::NotFound, "Unknown file_chooser method");
    }

    Status HandleSubscribe(const ServiceSubscribeContext &ctx) override
    {
        if (ctx.topic_id != static_cast<std::uint32_t>(proto::file_chooser::Topic::Requests)) {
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
            FailAllPending("System file picker unsubscribed");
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
            FailAllPending("System file picker disconnected");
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
    using MethodHandler = void (FileChooserService::*)(const ServiceCallContext &);

    struct PendingRequest {
        std::uint64_t dispatch_id{0};
        ClientId caller_client_id{0};
        std::uint64_t caller_req_id{0};
        PeerIdentity caller_peer;
        proto::file_chooser::Mode mode{proto::file_chooser::Mode::OpenFile};
        std::string parent_window;
        std::uint32_t max_items{1};
        bool request_write{false};
        ServiceResponder *responder{nullptr};
    };

    bool ProviderReady() const noexcept
    {
        return provider_client_id_ != 0U && provider_sub_id_ != 0U &&
               provider_responder_ != nullptr;
    }

    std::size_t CountPendingForClient(ClientId client_id) const noexcept
    {
        std::size_t count = 0;
        for (const auto &[id, item] : pending_) {
            (void)id;
            if (item.caller_client_id == client_id) {
                ++count;
            }
        }
        return count;
    }

    bool HasPendingParentWindow(std::string_view parent_window) const noexcept
    {
        if (parent_window.empty()) {
            return false;
        }
        for (const auto &[id, item] : pending_) {
            (void)id;
            if (item.parent_window == parent_window) {
                return true;
            }
        }
        return false;
    }

    void NotifyProviderCancel(std::uint64_t dispatch_id)
    {
        if (!ProviderReady()) {
            return;
        }

        proto::file_chooser::DispatchEvent ev;
        ev.kind = "cancel";
        ev.dispatch_id = dispatch_id;
        provider_responder_->EmitEvent(
            provider_client_id_, provider_sub_id_, proto::file_chooser::kServiceId,
            static_cast<std::uint32_t>(proto::file_chooser::Topic::Requests), proto::EncodeDto(ev));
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
                                      proto::file_chooser::kServiceId,
                                      static_cast<std::uint32_t>(proto::file_chooser::Method::Open),
                                      Status::Unavailable, proto::EncodeDto(err));
            }
        }
    }

    bool CancelPendingByCallerReq(ClientId client_id, std::uint64_t req_id, bool reply_to_open)
    {
        for (auto it = pending_.begin(); it != pending_.end(); ++it) {
            if (it->second.caller_client_id == client_id && it->second.caller_req_id == req_id) {
                const PendingRequest item = std::move(it->second);
                pending_.erase(it);
                NotifyProviderCancel(item.dispatch_id);
                if (reply_to_open && item.responder) {
                    const proto::ErrorDetail err{"File chooser request cancelled"};
                    item.responder->Reply(
                        item.caller_client_id, item.caller_req_id, proto::file_chooser::kServiceId,
                        static_cast<std::uint32_t>(proto::file_chooser::Method::Open),
                        Status::Cancelled, proto::EncodeDto(err));
                }
                return true;
            }
        }
        return false;
    }

    void RememberLastDir(const std::string &app_id, const std::filesystem::path &selected,
                         bool is_directory)
    {
        if (app_id.empty()) {
            return;
        }

        const std::filesystem::path dir = is_directory ? selected : selected.parent_path();
        if (dir.empty()) {
            return;
        }

        if (!last_dir_by_app_.contains(app_id) && last_dir_by_app_.size() >= kMaxRememberedApps) {
            last_dir_by_app_.erase(last_dir_by_app_.begin());
        }
        last_dir_by_app_[app_id] = dir.string();
    }

    void HandleRegisterProvider(const ServiceCallContext &ctx)
    {
        proto::file_chooser::RegisterProvider req;
        if (!proto::DecodeDto(ctx.payload, req)) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid register_provider payload");
            return;
        }

        if (provider_client_id_ != 0U && provider_client_id_ != ctx.client_id) {
            ctx.ReplyError(Status::Busy, "Another file chooser provider is already registered");
            return;
        }

        provider_client_id_ = ctx.client_id;
        provider_responder_ = ctx.responder;
        policy_.RecordAudit(
            *ctx.peer, proto::file_chooser::kServiceId,
            static_cast<std::uint32_t>(proto::file_chooser::Method::RegisterProvider), Status::Ok,
            "registered provider: " + req.provider_name);
        ctx.ReplyDto(proto::file_chooser::RegisterProviderReply{true});
    }

    void HandleOpen(const ServiceCallContext &ctx)
    {
        proto::file_chooser::Open req;
        if (!proto::DecodeDto(ctx.payload, req) || !ValidOpenRequest(req)) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid file_chooser.open request");
            return;
        }

        if (!ProviderReady()) {
            ctx.ReplyError(Status::Unavailable, "System file picker service is not running");
            return;
        }

        const auto mode = static_cast<proto::file_chooser::Mode>(req.mode);
        if (mode == proto::file_chooser::Mode::SaveFile &&
            !HasCapability(*ctx.peer, PRISM_SVC_CAP_FS_WRITE)) {
            ctx.ReplyError(Status::PermissionDenied, "SaveFile requires fs.write capability");
            return;
        }

        if (HasPendingParentWindow(req.parent_window)) {
            ctx.ReplyError(Status::Busy, "A file chooser dialog is already open for this window");
            return;
        }

        if (CountPendingForClient(ctx.client_id) >= kMaxPendingPerClient) {
            ctx.ReplyError(Status::Busy, "Too many concurrent file chooser requests");
            return;
        }

        const std::uint32_t max_items =
            mode == proto::file_chooser::Mode::OpenFiles
                ? std::clamp<std::uint32_t>(req.max_items == 0U ? 32U : req.max_items, 1U,
                                            kMaxSelectItems)
                : 1U;
        req.max_items = max_items;

        PendingRequest pending;
        pending.dispatch_id = next_dispatch_id_++;
        pending.caller_client_id = ctx.client_id;
        pending.caller_req_id = ctx.req_id;
        pending.caller_peer = *ctx.peer;
        pending.mode = mode;
        pending.parent_window = req.parent_window;
        pending.max_items = max_items;
        pending.request_write = req.request_write || (mode == proto::file_chooser::Mode::SaveFile);
        pending.responder = ctx.responder;

        proto::file_chooser::DispatchEvent ev;
        ev.kind = "open";
        ev.dispatch_id = pending.dispatch_id;
        ev.caller_app_id = ctx.peer->app_id;
        if (req.initial_dir_token == "last") {
            const auto it = last_dir_by_app_.find(ctx.peer->app_id);
            if (it != last_dir_by_app_.end()) {
                ev.resolved_initial_dir = it->second;
            }
        }
        ev.request = std::move(req);

        pending_.emplace(pending.dispatch_id, std::move(pending));
        provider_responder_->EmitEvent(
            provider_client_id_, provider_sub_id_, proto::file_chooser::kServiceId,
            static_cast<std::uint32_t>(proto::file_chooser::Topic::Requests), proto::EncodeDto(ev));
    }

    void HandleCancelRequest(const ServiceCallContext &ctx)
    {
        proto::file_chooser::Cancel req;
        if (!proto::DecodeDto(ctx.payload, req) || req.request_id == 0U) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid cancel request");
            return;
        }

        const bool cancelled = CancelPendingByCallerReq(ctx.client_id, req.request_id, true);
        ctx.ReplyDto(proto::file_chooser::CancelReply{cancelled});
    }

    void HandleComplete(const ServiceCallContext &ctx)
    {
        if (ctx.client_id != provider_client_id_) {
            ctx.ReplyError(Status::PermissionDenied, "Caller is not the registered picker");
            return;
        }

        proto::file_chooser::Complete req;
        if (!proto::DecodeDto(ctx.payload, req) || req.dispatch_id == 0U) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid complete payload");
            return;
        }

        const auto it = pending_.find(req.dispatch_id);
        if (it == pending_.end()) {
            ctx.ReplyDto(proto::file_chooser::CompleteReply{false});
            return;
        }

        const PendingRequest pending = std::move(it->second);
        pending_.erase(it);

        proto::file_chooser::OpenReply caller_reply;
        if (!req.accepted) {
            policy_.RecordAudit(pending.caller_peer, proto::file_chooser::kServiceId,
                                static_cast<std::uint32_t>(proto::file_chooser::Method::Open),
                                Status::Ok, "file chooser cancelled by user");
            pending.responder->Reply(pending.caller_client_id, pending.caller_req_id,
                                     proto::file_chooser::kServiceId,
                                     static_cast<std::uint32_t>(proto::file_chooser::Method::Open),
                                     Status::Ok, proto::EncodeDto(caller_reply));
            ctx.ReplyDto(proto::file_chooser::CompleteReply{true});
            return;
        }

        const bool expect_dir = pending.mode == proto::file_chooser::Mode::SelectFolder;
        const bool allow_create = pending.mode == proto::file_chooser::Mode::SaveFile;
        const bool caller_can_write = HasCapability(pending.caller_peer, PRISM_SVC_CAP_FS_WRITE);
        const bool want_write = pending.request_write && caller_can_write;

        std::set<std::string> seen;
        std::filesystem::path last_selected;
        for (const auto &raw_path : req.selected_paths) {
            if (caller_reply.items.size() >= pending.max_items) {
                break;
            }
            if (!seen.insert(raw_path).second) {
                continue;
            }

            const std::filesystem::path target(raw_path);
            bool grant_writable = want_write;
            if (grant_writable && !allow_create) {
                grant_writable = (::access(target.c_str(), W_OK) == 0);
            }

            auto granted = grants_->IssueGrant(pending.caller_client_id, pending.caller_peer.app_id,
                                               pending.caller_peer.pid, target, expect_dir,
                                               grant_writable, allow_create);
            if (!granted) {
                continue;
            }

            last_selected = target;
            caller_reply.items.push_back(std::move(*granted));
        }

        if (caller_reply.items.empty()) {
            const proto::ErrorDetail err{"Selected file path could not be authorized"};
            pending.responder->Reply(pending.caller_client_id, pending.caller_req_id,
                                     proto::file_chooser::kServiceId,
                                     static_cast<std::uint32_t>(proto::file_chooser::Method::Open),
                                     Status::PermissionDenied, proto::EncodeDto(err));
            ctx.ReplyDto(proto::file_chooser::CompleteReply{true});
            return;
        }

        caller_reply.accepted = true;
        RememberLastDir(pending.caller_peer.app_id, last_selected, expect_dir);
        policy_.RecordAudit(pending.caller_peer, proto::file_chooser::kServiceId,
                            static_cast<std::uint32_t>(proto::file_chooser::Method::Open),
                            Status::Ok,
                            "granted " + std::to_string(caller_reply.items.size()) + " item(s)");

        pending.responder->Reply(pending.caller_client_id, pending.caller_req_id,
                                 proto::file_chooser::kServiceId,
                                 static_cast<std::uint32_t>(proto::file_chooser::Method::Open),
                                 Status::Ok, proto::EncodeDto(caller_reply));
        ctx.ReplyDto(proto::file_chooser::CompleteReply{true});
    }

    std::shared_ptr<SessionGrantStore> grants_;
    BrokerPolicyEngine &policy_;
    ClientId provider_client_id_{0};
    std::uint64_t provider_sub_id_{0};
    ServiceResponder *provider_responder_{nullptr};
    std::uint64_t next_dispatch_id_{1};
    std::unordered_map<std::uint64_t, PendingRequest> pending_;
    std::unordered_map<std::string, std::string> last_dir_by_app_;
};

} // namespace

std::unique_ptr<IServiceModule> CreateFileChooserService(std::shared_ptr<SessionGrantStore> grants,
                                                         BrokerPolicyEngine &policy)
{
    if (!grants) {
        grants = std::make_shared<SessionGrantStore>();
    }
    return std::make_unique<FileChooserService>(std::move(grants), policy);
}

} // namespace prism::svc
