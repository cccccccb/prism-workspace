#include "dialog_provider.hpp"

#include <algorithm>
#include <span>
#include <utility>

namespace prism::portal {

namespace {

constexpr std::size_t kMaxFields = 8U;
constexpr std::size_t kMaxActions = 4U;
constexpr std::size_t kMaxPendingPerClient = 4U;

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
        if (static_cast<std::uint8_t>(field.kind) >
            static_cast<std::uint8_t>(proto::dialog::FieldKind::Checkbox)) {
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
        if (static_cast<std::uint8_t>(action.role) >
            static_cast<std::uint8_t>(proto::dialog::ActionRole::Destructive)) {
            return false;
        }
    }
    return true;
}

bool ValidShowRequest(const proto::dialog::Show &req)
{
    if (static_cast<std::uint8_t>(req.tone) >
        static_cast<std::uint8_t>(proto::dialog::Tone::Danger)) {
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
    ok.role = proto::dialog::ActionRole::Primary;
    ok.is_default = true;
    ok.is_cancel = true;
    actions.push_back(std::move(ok));
}

} // namespace

DialogProvider::DialogProvider(svc::ServiceClientConnection &conn,
                               std::shared_ptr<const ir::CompiledPackageIR> ir,
                               WindowConfigBuilder build_win_cfg)
    : conn_(conn), ir_(std::move(ir)), build_win_cfg_(std::move(build_win_cfg))
{
}

void DialogProvider::HandleCall(const svc::ProviderCallContext &ctx)
{
    switch (static_cast<proto::dialog::Method>(ctx.method_id)) {
    case proto::dialog::Method::Show:
        HandleShow(ctx);
        return;
    case proto::dialog::Method::Cancel:
        HandleCancelMethod(ctx);
        return;
    }

    ctx.ReplyError(svc::Status::NotFound, "Unknown dialog method");
}

void DialogProvider::HandleCancel(std::uint64_t proxy_req_id)
{
    pending_.erase(proxy_req_id);
    const auto it = active_windows_.find(proxy_req_id);
    if (it != active_windows_.end()) {
        if (it->second) {
            it->second->Close();
        }
        active_windows_.erase(it);
    }
}

void DialogProvider::OnCallerDisconnected(const svc::CallerContext &caller)
{
    std::vector<std::uint64_t> orphaned;
    for (const auto &[req_id, item] : pending_) {
        if (item.caller_client_id == caller.client_id) {
            orphaned.push_back(req_id);
        }
    }
    for (const std::uint64_t req_id : orphaned) {
        HandleCancel(req_id);
    }
}

void DialogProvider::CollectWakeFds(std::vector<pollfd> &out) const
{
    for (const auto &[id, win] : active_windows_) {
        (void)id;
        if (win) {
            win->CollectWakeFds(out);
        }
    }
}

void DialogProvider::PumpWindows()
{
    std::vector<std::uint64_t> ids;
    ids.reserve(active_windows_.size());
    for (const auto &[id, win] : active_windows_) {
        (void)win;
        ids.push_back(id);
    }
    for (const std::uint64_t id : ids) {
        const auto it = active_windows_.find(id);
        if (it != active_windows_.end() && it->second) {
            it->second->Pump();
        }
    }
}

void DialogProvider::ReapFinished()
{
    for (auto it = active_windows_.begin(); it != active_windows_.end();) {
        if (!it->second || it->second->Finished()) {
            it = active_windows_.erase(it);
        } else {
            ++it;
        }
    }
}

void DialogProvider::ClearAll()
{
    active_windows_.clear();
    pending_.clear();
}

void DialogProvider::HandleShow(const svc::ProviderCallContext &ctx)
{
    proto::dialog::Show req;
    if (!proto::DecodeDto(ctx.payload, req) || !ValidShowRequest(req)) {
        ctx.ReplyError(svc::Status::InvalidArgument, "Invalid dialog.show request");
        return;
    }

    if (req.parent_window.empty() && !ctx.caller.HasCapability(PRISM_SVC_CAP_DIALOG_SYSTEM)) {
        ctx.ReplyError(svc::Status::PermissionDenied,
                       "System-wide modal without parent_window requires dialog.system");
        return;
    }

    const QuotaCheck quota = CheckQuota(ctx.caller.client_id, req.parent_window);
    if (quota.parent_busy) {
        ctx.ReplyError(svc::Status::Busy, "A modal dialog is already open for this window");
        return;
    }
    if (quota.client_count >= kMaxPendingPerClient) {
        ctx.ReplyError(svc::Status::Busy, "Too many concurrent dialog requests");
        return;
    }

    NormalizeActions(req.actions);

    const PortalWindowConfig win_cfg = build_win_cfg_ ? build_win_cfg_() : PortalWindowConfig{};
    auto win = std::make_unique<DialogWindow>(
        ctx.proxy_req_id, req, ir_, win_cfg,
        std::bind_front(&DialogProvider::HandleWindowCompletion, this));
    if (!win->Open()) {
        ctx.ReplyError(svc::Status::Unavailable, "Failed to open modal dialog surface");
        return;
    }

    PendingDialog entry;
    entry.proxy_req_id = ctx.proxy_req_id;
    entry.caller_client_id = ctx.caller.client_id;
    entry.caller_req_id = ctx.caller.caller_req_id;
    entry.parent_window = req.parent_window;
    for (const auto &action : req.actions) {
        entry.allowed_actions.insert(action.id);
    }
    for (const auto &field : req.fields) {
        if (field.kind == proto::dialog::FieldKind::Checkbox) {
            entry.allowed_checkbox_fields.insert(field.id);
        } else {
            entry.allowed_text_fields.insert(field.id);
        }
    }

    pending_.emplace(ctx.proxy_req_id, std::move(entry));
    active_windows_.emplace(ctx.proxy_req_id, std::move(win));
}

void DialogProvider::HandleCancelMethod(const svc::ProviderCallContext &ctx)
{
    proto::dialog::Cancel req;
    if (!proto::DecodeDto(ctx.payload, req) || req.request_id == 0U) {
        ctx.ReplyError(svc::Status::InvalidArgument, "Invalid dialog.cancel request");
        return;
    }

    std::uint64_t target_proxy = 0U;
    for (const auto &[proxy_id, item] : pending_) {
        if (item.caller_client_id == ctx.caller.client_id && item.caller_req_id == req.request_id) {
            target_proxy = proxy_id;
            break;
        }
    }

    if (target_proxy == 0U) {
        ctx.ReplyDto(proto::dialog::CancelReply{false});
        return;
    }

    HandleCancel(target_proxy);
    ReplyShowError(target_proxy, svc::Status::Cancelled, "Dialog request cancelled");
    ctx.ReplyDto(proto::dialog::CancelReply{true});
}

void DialogProvider::HandleWindowCompletion(DialogCompletion completion)
{
    const auto it = pending_.find(completion.dispatch_id);
    if (it == pending_.end()) {
        return;
    }

    const PendingDialog pending = std::move(it->second);
    pending_.erase(it);

    proto::dialog::ShowReply reply;
    reply.dismissed = completion.dismissed;
    if (!completion.dismissed) {
        if (pending.allowed_actions.contains(completion.action_id)) {
            reply.action_id = std::move(completion.action_id);
        } else {
            reply.dismissed = true;
        }
    }

    for (const auto &[key, value] : completion.field_values) {
        if (pending.allowed_text_fields.contains(key)) {
            reply.field_values.emplace(key, value);
        }
    }
    for (const auto &[key, value] : completion.checkbox_values) {
        if (pending.allowed_checkbox_fields.contains(key)) {
            reply.checkbox_values.emplace(key, value);
        }
    }

    const auto bytes = proto::EncodeDto(reply);
    conn_.SendReply(pending.proxy_req_id, proto::dialog::kServiceId,
                    static_cast<std::uint32_t>(proto::dialog::Method::Show), svc::Status::Ok, bytes,
                    static_cast<std::uint8_t>(svc::FrameFlags::JsonDto), -1);
    conn_.Flush();
}

DialogProvider::QuotaCheck DialogProvider::CheckQuota(std::uint64_t caller_client_id,
                                                      std::string_view parent_window) const noexcept
{
    QuotaCheck check;
    for (const auto &[id, item] : pending_) {
        (void)id;
        if (item.caller_client_id == caller_client_id) {
            ++check.client_count;
        }
        if (!parent_window.empty() && item.parent_window == parent_window) {
            check.parent_busy = true;
        }
    }
    return check;
}

void DialogProvider::ReplyShowError(std::uint64_t proxy_req_id, svc::Status status,
                                    std::string_view message)
{
    const proto::ErrorDetail detail{std::string(message)};
    const auto bytes = proto::EncodeDto(detail);
    conn_.SendReply(proxy_req_id, proto::dialog::kServiceId,
                    static_cast<std::uint32_t>(proto::dialog::Method::Show), status, bytes,
                    static_cast<std::uint8_t>(svc::FrameFlags::JsonDto), -1);
    conn_.Flush();
}

} // namespace prism::portal
