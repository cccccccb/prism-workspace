#include "notify_provider.hpp"

#include <algorithm>
#include <span>
#include <utility>

namespace prism::portal {

namespace {

constexpr std::size_t kMaxActions = 2U;
constexpr std::size_t kMaxActivePerClient = 8U;
constexpr std::uint32_t kMaxTimeoutMs = 60000U;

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
    if (static_cast<std::uint8_t>(req.scope) >
        static_cast<std::uint8_t>(proto::notify::Scope::Desktop)) {
        return false;
    }
    if (static_cast<std::uint8_t>(req.tone) >
        static_cast<std::uint8_t>(proto::notify::Tone::Error)) {
        return false;
    }
    if (req.title.empty() || req.title.size() > 140U || req.message.size() > 480U ||
        req.parent_window.size() > 256U || req.icon.size() > 64U || req.replace_key.size() > 96U) {
        return false;
    }
    if (!req.icon.empty() && !ValidIdentifier(req.icon)) {
        return false;
    }
    if (req.scope == proto::notify::Scope::Window && req.parent_window.empty()) {
        return false;
    }
    return ValidActions(req.actions);
}

bool RequiresSystemCapability(const proto::notify::Send &req) noexcept
{
    return req.timeout_ms == 0U && req.scope == proto::notify::Scope::Desktop &&
           (req.tone == proto::notify::Tone::Warning || req.tone == proto::notify::Tone::Error);
}

} // namespace

NotifyProvider::NotifyProvider(svc::ServiceClientConnection &client, svc::ServiceProviderHost &host,
                               std::shared_ptr<const ir::CompiledPackageIR> desktop_ir,
                               std::shared_ptr<const ir::CompiledPackageIR> toast_ir,
                               WindowConfigBuilder build_win_cfg)
    : client_(client), host_(host), toast_ir_(std::move(toast_ir)),
      build_win_cfg_(std::move(build_win_cfg))
{
    desktop_notify_ = std::make_unique<NotifyDesktopWindow>(
        std::move(desktop_ir), std::bind_front(&NotifyProvider::HandleWindowReport, this));
}

NotifyProvider::~NotifyProvider()
{
    ClearAll();
}

void NotifyProvider::HandleCall(const svc::ProviderCallContext &ctx)
{
    switch (static_cast<proto::notify::Method>(ctx.method_id)) {
    case proto::notify::Method::Send:
        HandleSend(ctx);
        return;
    case proto::notify::Method::Close:
        HandleClose(ctx);
        return;
    }

    ctx.ReplyError(svc::Status::NotFound, "Unknown notify method");
}

void NotifyProvider::HandleSubscribe(const svc::ProviderSubscribeContext &ctx)
{
    if (ctx.topic_id != static_cast<std::uint32_t>(proto::notify::Topic::Events)) {
        ctx.Reject(svc::Status::NotFound, "Unknown notify topic");
        return;
    }

    caller_subs_[ctx.caller.client_id].push_back(ctx.proxy_sub_id);
    sub_to_caller_.emplace(ctx.proxy_sub_id, ctx.caller.client_id);
    ctx.Accept();
}

void NotifyProvider::HandleUnsubscribe(std::uint64_t proxy_sub_id)
{
    const auto rev = sub_to_caller_.find(proxy_sub_id);
    if (rev == sub_to_caller_.end()) {
        return;
    }

    const std::uint64_t caller_id = rev->second;
    sub_to_caller_.erase(rev);

    const auto it = caller_subs_.find(caller_id);
    if (it != caller_subs_.end()) {
        std::erase(it->second, proxy_sub_id);
        if (it->second.empty()) {
            caller_subs_.erase(it);
        }
    }
}

void NotifyProvider::OnCallerDisconnected(const svc::CallerContext &caller)
{
    if (const auto sub_it = caller_subs_.find(caller.client_id); sub_it != caller_subs_.end()) {
        for (const std::uint64_t sub_id : sub_it->second) {
            sub_to_caller_.erase(sub_id);
        }
        caller_subs_.erase(sub_it);
    }

    std::vector<std::uint64_t> orphaned;
    for (const auto &[id, item] : active_) {
        if (item.caller_client_id == caller.client_id) {
            orphaned.push_back(id);
        }
    }
    for (const std::uint64_t id : orphaned) {
        active_.erase(id);
        CloseVisual(id);
    }

    for (auto &item : history_) {
        if (item.caller_client_id == caller.client_id) {
            item.caller_client_id = 0U;
            item.actions.clear();
        }
    }
}

void NotifyProvider::CollectWakeFds(std::vector<pollfd> &out) const
{
    if (desktop_notify_ && desktop_notify_->Active()) {
        desktop_notify_->CollectWakeFds(out);
    }
    for (const auto &[id, win] : active_toasts_) {
        (void)id;
        if (win) {
            win->CollectWakeFds(out);
        }
    }
}

void NotifyProvider::PumpWindows()
{
    if (desktop_notify_ && desktop_notify_->Active()) {
        desktop_notify_->Pump();
    }

    std::vector<std::uint64_t> toast_ids;
    toast_ids.reserve(active_toasts_.size());
    for (const auto &[id, win] : active_toasts_) {
        (void)win;
        toast_ids.push_back(id);
    }
    for (const std::uint64_t id : toast_ids) {
        const auto it = active_toasts_.find(id);
        if (it != active_toasts_.end() && it->second) {
            it->second->Pump();
        }
    }
}

void NotifyProvider::ReapFinished()
{
    for (auto it = active_toasts_.begin(); it != active_toasts_.end();) {
        if (!it->second || it->second->Finished()) {
            it = active_toasts_.erase(it);
        } else {
            ++it;
        }
    }
}

void NotifyProvider::ClearAll()
{
    active_toasts_.clear();
    if (desktop_notify_) {
        desktop_notify_->CloseAll();
    }
    active_.clear();
    caller_subs_.clear();
    sub_to_caller_.clear();
    shell_registered_ = false;
    dnd_get_req_id_ = 0;
    dnd_sub_id_ = 0;
    shell_actions_sub_id_ = 0;
}

bool NotifyProvider::HasActiveWindows() const noexcept
{
    return !active_toasts_.empty() || (desktop_notify_ && desktop_notify_->Active());
}

void NotifyProvider::HandleSend(const svc::ProviderCallContext &ctx)
{
    proto::notify::Send req;
    if (!proto::DecodeDto(ctx.payload, req) || !ValidSendRequest(req)) {
        ctx.ReplyError(svc::Status::InvalidArgument, "Invalid notify.send request");
        return;
    }

    if (RequiresSystemCapability(req) && !ctx.caller.HasCapability(PRISM_SVC_CAP_NOTIFY_SYSTEM)) {
        ctx.ReplyError(svc::Status::PermissionDenied,
                       "Sticky warning/error desktop notifications require notify.system");
        return;
    }

    if (req.timeout_ms > kMaxTimeoutMs) {
        req.timeout_ms = kMaxTimeoutMs;
    }

    const CallerInspection quota = InspectCallerActive(ctx.caller.client_id, req.replace_key);
    if (quota.replaceable_id == 0U && quota.active_count >= kMaxActivePerClient) {
        ctx.ReplyError(svc::Status::Busy, "Too many active notifications for this client");
        return;
    }

    if (quota.replaceable_id != 0U) {
        active_.erase(quota.replaceable_id);
        CloseVisual(quota.replaceable_id);

        proto::notify::ClientEvent replaced;
        replaced.notification_id = quota.replaceable_id;
        replaced.kind = "closed";
        replaced.close_reason = proto::notify::CloseReason::Replaced;
        EmitClientEvent(ctx.caller.client_id, replaced);
    }

    const std::uint64_t assigned_id = next_notification_id_++;
    ActiveNotification record;
    record.id = assigned_id;
    record.caller_client_id = ctx.caller.client_id;
    record.replace_key = req.replace_key;
    for (const auto &action : req.actions) {
        record.allowed_actions.insert(action.id);
    }

    const PortalWindowConfig win_cfg = build_win_cfg_ ? build_win_cfg_() : PortalWindowConfig{};
    NotifyEntry entry = BuildNotifyEntry(assigned_id, req);

    const bool is_desktop =
        req.scope == proto::notify::Scope::Desktop || entry.parent_window.empty();
    if (is_desktop) {
        RecordHistory(assigned_id, ctx.caller.client_id, req.replace_key, entry);
        PublishShellItem(false);
        PublishShellPanel();
    }

    ctx.ReplyDto(proto::notify::SendReply{assigned_id});

    if (is_desktop) {
        if (dnd_enabled_) {
            return;
        }
        active_.emplace(assigned_id, std::move(record));
        if (!desktop_notify_ || !desktop_notify_->Push(std::move(entry), win_cfg)) {
            active_.erase(assigned_id);
            proto::notify::ClientEvent closed;
            closed.notification_id = assigned_id;
            closed.kind = "closed";
            closed.close_reason = proto::notify::CloseReason::Expired;
            EmitClientEvent(ctx.caller.client_id, closed);
        }
        return;
    }

    active_.emplace(assigned_id, std::move(record));

    for (auto it = active_toasts_.begin(); it != active_toasts_.end();) {
        if (it->second && it->second->ParentWindow() == entry.parent_window) {
            const std::uint64_t replaced_id = it->first;
            it->second->Close();
            it = active_toasts_.erase(it);
            HandleWindowReport(
                NotifyReport{replaced_id, "closed", {}, proto::notify::CloseReason::Replaced});
        } else {
            ++it;
        }
    }

    auto toast = std::make_unique<NotifyToastWindow>(
        std::move(entry), toast_ir_, win_cfg,
        std::bind_front(&NotifyProvider::HandleWindowReport, this));
    if (!toast->Open()) {
        HandleWindowReport(
            NotifyReport{assigned_id, "closed", {}, proto::notify::CloseReason::Dismissed});
        return;
    }

    active_toasts_.emplace(assigned_id, std::move(toast));
}

void NotifyProvider::HandleClose(const svc::ProviderCallContext &ctx)
{
    proto::notify::Close req;
    if (!proto::DecodeDto(ctx.payload, req) || req.notification_id == 0U) {
        ctx.ReplyError(svc::Status::InvalidArgument, "Invalid notify.close request");
        return;
    }

    bool removed_any = false;
    const auto it = active_.find(req.notification_id);
    if (it != active_.end() && it->second.caller_client_id == ctx.caller.client_id) {
        active_.erase(it);
        CloseVisual(req.notification_id);
        removed_any = true;
    }

    for (const auto &hist : history_) {
        if (hist.id == req.notification_id && hist.caller_client_id == ctx.caller.client_id) {
            RemoveFromHistory(req.notification_id);
            PublishShellItem(false);
            PublishShellPanel();
            removed_any = true;
            break;
        }
    }

    if (removed_any) {
        proto::notify::ClientEvent closed;
        closed.notification_id = req.notification_id;
        closed.kind = "closed";
        closed.close_reason = proto::notify::CloseReason::ClosedByCaller;
        EmitClientEvent(ctx.caller.client_id, closed);
    }

    ctx.ReplyDto(proto::notify::CloseReply{removed_any});
}

void NotifyProvider::HandleWindowReport(NotifyReport report)
{
    const auto it = active_.find(report.notification_id);
    if (it == active_.end()) {
        return;
    }

    const std::uint64_t owner_id = it->second.caller_client_id;
    proto::notify::ClientEvent out;
    out.notification_id = report.notification_id;

    if (report.kind == "action") {
        if (!it->second.allowed_actions.contains(report.action_id)) {
            return;
        }
        out.kind = "action";
        out.action_id = std::move(report.action_id);
        EmitClientEvent(owner_id, out);
        RemoveFromHistory(report.notification_id);
        PublishShellItem(false);
        PublishShellPanel();
        return;
    }

    if (report.kind == "closed") {
        out.kind = "closed";
        out.close_reason = report.close_reason;
        active_.erase(it);
        EmitClientEvent(owner_id, out);
        if (report.close_reason == proto::notify::CloseReason::Dismissed) {
            RemoveFromHistory(report.notification_id);
            PublishShellItem(false);
            PublishShellPanel();
        }
    }
}

void NotifyProvider::CloseVisual(std::uint64_t notification_id)
{
    if (desktop_notify_) {
        desktop_notify_->CloseById(notification_id);
    }
    const auto it = active_toasts_.find(notification_id);
    if (it != active_toasts_.end()) {
        if (it->second) {
            it->second->Close();
        }
        active_toasts_.erase(it);
    }
}

void NotifyProvider::EmitClientEvent(std::uint64_t caller_client_id,
                                     const proto::notify::ClientEvent &event)
{
    if (caller_client_id == 0U) {
        return;
    }
    const auto it = caller_subs_.find(caller_client_id);
    if (it == caller_subs_.end()) {
        return;
    }

    const auto payload = proto::EncodeDto(event);
    for (const std::uint64_t sub_id : it->second) {
        host_.EmitEvent(sub_id, proto::notify::kServiceId,
                        static_cast<std::uint32_t>(proto::notify::Topic::Events), payload);
    }
}

NotifyProvider::CallerInspection
NotifyProvider::InspectCallerActive(std::uint64_t caller_client_id,
                                    std::string_view replace_key) const noexcept
{
    CallerInspection info;
    for (const auto &[id, item] : active_) {
        if (item.caller_client_id != caller_client_id) {
            continue;
        }
        ++info.active_count;
        if (!replace_key.empty() && item.replace_key == replace_key) {
            info.replaceable_id = id;
        }
    }
    return info;
}

} // namespace prism::portal
