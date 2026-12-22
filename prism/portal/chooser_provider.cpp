#include "chooser_provider.hpp"

#include "prism/protocols/fs.hpp"

#include <algorithm>
#include <set>
#include <unistd.h>
#include <utility>

namespace prism::portal {

namespace {

constexpr std::size_t kMaxFilters = 16U;
constexpr std::uint32_t kMaxSelectItems = 64U;
constexpr std::size_t kMaxPendingPerClient = 4U;
constexpr std::size_t kMaxRememberedApps = 128U;

bool ValidSuggestedName(std::string_view name) noexcept
{
    return name.size() <= 255U && name.find('/') == std::string_view::npos &&
           name.find('\0') == std::string_view::npos && name != "." && name != "..";
}

bool ValidOpenRequest(const proto::file_chooser::Open &req) noexcept
{
    if (static_cast<std::uint8_t>(req.mode) >
        static_cast<std::uint8_t>(proto::file_chooser::Mode::SelectFolder)) {
        return false;
    }
    if (req.title.size() > 160U || req.accept_label.size() > 64U ||
        req.parent_window.size() > 256U || req.initial_dir_token.size() > 64U ||
        req.filters.size() > kMaxFilters || !ValidSuggestedName(req.suggested_name)) {
        return false;
    }
    return true;
}

} // namespace

FileChooserProvider::FileChooserProvider(svc::ServiceClientConnection &conn,
                                         SidebarRegistry &sidebar,
                                         std::shared_ptr<const ir::CompiledPackageIR> ir,
                                         WindowConfigBuilder build_win_cfg)
    : conn_(conn), sidebar_(sidebar), ir_(std::move(ir)), build_win_cfg_(std::move(build_win_cfg))
{
}

void FileChooserProvider::HandleCall(const svc::ProviderCallContext &ctx)
{
    switch (static_cast<proto::file_chooser::Method>(ctx.method_id)) {
    case proto::file_chooser::Method::Open:
        HandleOpen(ctx);
        return;
    case proto::file_chooser::Method::Cancel:
        HandleCancelMethod(ctx);
        return;
    }

    ctx.ReplyError(svc::Status::NotFound, "Unknown file_chooser method");
}

void FileChooserProvider::HandleCancel(std::uint64_t proxy_req_id)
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

void FileChooserProvider::OnCallerDisconnected(const svc::CallerContext &caller)
{
    std::vector<std::uint64_t> orphaned;
    for (const auto &[req_id, item] : pending_) {
        if (item.caller.client_id == caller.client_id) {
            orphaned.push_back(req_id);
        }
    }
    for (const std::uint64_t req_id : orphaned) {
        HandleCancel(req_id);
    }
}

bool FileChooserProvider::HandleServiceReply(const svc::Frame &frame)
{
    const auto mint_it = pending_mints_.find(frame.header.req_id);
    if (mint_it == pending_mints_.end()) {
        return false;
    }

    const PendingMint mint = std::move(mint_it->second);
    pending_mints_.erase(mint_it);

    const auto pend_it = pending_.find(mint.proxy_req_id);
    if (pend_it == pending_.end()) {
        return true;
    }

    auto &pending = pend_it->second;
    if (static_cast<svc::Status>(frame.header.status_code) == svc::Status::Ok) {
        proto::fs::MintGrantReply reply;
        if (proto::DecodeDto(frame.payload, reply) && reply.granted) {
            proto::file_chooser::GrantedFileItem item;
            item.grant_id = std::move(reply.item.grant_id);
            item.display_name = std::move(reply.item.display_name);
            item.mime_type = std::move(reply.item.mime_type);
            item.size_bytes = reply.item.size_bytes;
            item.mtime_ms = reply.item.mtime_ms;
            item.is_directory = reply.item.is_directory;
            item.writable = reply.item.writable;
            pending.last_selected = mint.target_path;
            pending.minted_items.push_back(std::move(item));
        }
    }

    if (pending.pending_mints > 0U) {
        --pending.pending_mints;
    }
    if (pending.pending_mints == 0U) {
        FinishMinting(mint.proxy_req_id);
    }
    return true;
}

void FileChooserProvider::CollectWakeFds(std::vector<pollfd> &out) const
{
    for (const auto &[id, win] : active_windows_) {
        (void)id;
        if (win) {
            win->CollectWakeFds(out);
        }
    }
}

void FileChooserProvider::OnSidebarUpdated()
{
    for (const auto &[id, win] : active_windows_) {
        (void)id;
        if (win) {
            win->OnSidebarUpdated();
        }
    }
}

void FileChooserProvider::PumpWindows()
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

void FileChooserProvider::ReapFinished()
{
    for (auto it = active_windows_.begin(); it != active_windows_.end();) {
        if (!it->second || it->second->Finished()) {
            it = active_windows_.erase(it);
        } else {
            ++it;
        }
    }
}

void FileChooserProvider::ClearAll()
{
    active_windows_.clear();
    pending_.clear();
    pending_mints_.clear();
}

void FileChooserProvider::HandleOpen(const svc::ProviderCallContext &ctx)
{
    proto::file_chooser::Open req;
    if (!proto::DecodeDto(ctx.payload, req) || !ValidOpenRequest(req)) {
        ctx.ReplyError(svc::Status::InvalidArgument, "Invalid file_chooser.open request");
        return;
    }

    if (req.mode == proto::file_chooser::Mode::SaveFile &&
        !ctx.caller.HasCapability(PRISM_SVC_CAP_FS_WRITE)) {
        ctx.ReplyError(svc::Status::PermissionDenied, "SaveFile requires fs.write capability");
        return;
    }

    if (HasPendingParentWindow(req.parent_window)) {
        ctx.ReplyError(svc::Status::Busy, "A file chooser dialog is already open for this window");
        return;
    }

    if (CountPendingForCaller(ctx.caller.client_id) >= kMaxPendingPerClient) {
        ctx.ReplyError(svc::Status::Busy, "Too many concurrent file chooser requests");
        return;
    }

    const std::uint32_t max_items =
        req.mode == proto::file_chooser::Mode::OpenFiles
            ? std::clamp<std::uint32_t>(req.max_items == 0U ? 32U : req.max_items, 1U,
                                        kMaxSelectItems)
            : 1U;
    req.max_items = max_items;

    std::string resolved_initial_dir;
    if (req.initial_dir_token == "last") {
        const auto it = last_dir_by_app_.find(ctx.caller.app_id);
        if (it != last_dir_by_app_.end()) {
            resolved_initial_dir = it->second;
        }
    }

    sidebar_.RefreshAll();
    const PortalWindowConfig win_cfg = build_win_cfg_ ? build_win_cfg_() : PortalWindowConfig{};
    auto win = std::make_unique<FileChooserWindow>(
        ctx.proxy_req_id, req, resolved_initial_dir, sidebar_, ir_, win_cfg,
        std::bind_front(&FileChooserProvider::HandleWindowCompletion, this));
    if (!win->Open()) {
        ctx.ReplyError(svc::Status::Unavailable, "Failed to open file chooser surface");
        return;
    }

    PendingChooser entry;
    entry.proxy_req_id = ctx.proxy_req_id;
    entry.caller = ctx.caller;
    entry.mode = req.mode;
    entry.parent_window = req.parent_window;
    entry.max_items = max_items;
    entry.request_write = req.request_write || (req.mode == proto::file_chooser::Mode::SaveFile);

    pending_.emplace(ctx.proxy_req_id, std::move(entry));
    active_windows_.emplace(ctx.proxy_req_id, std::move(win));
}

void FileChooserProvider::HandleCancelMethod(const svc::ProviderCallContext &ctx)
{
    proto::file_chooser::Cancel req;
    if (!proto::DecodeDto(ctx.payload, req) || req.request_id == 0U) {
        ctx.ReplyError(svc::Status::InvalidArgument, "Invalid cancel request");
        return;
    }

    std::uint64_t target_proxy = 0U;
    for (const auto &[proxy_id, item] : pending_) {
        if (item.caller.client_id == ctx.caller.client_id &&
            item.caller.caller_req_id == req.request_id) {
            target_proxy = proxy_id;
            break;
        }
    }

    if (target_proxy == 0U) {
        ctx.ReplyDto(proto::file_chooser::CancelReply{false});
        return;
    }

    HandleCancel(target_proxy);
    ReplyOpenError(target_proxy, svc::Status::Cancelled, "File chooser request cancelled");
    ctx.ReplyDto(proto::file_chooser::CancelReply{true});
}

void FileChooserProvider::HandleWindowCompletion(FileChooserCompletion completion)
{
    const auto it = pending_.find(completion.dispatch_id);
    if (it == pending_.end()) {
        return;
    }

    if (!completion.accepted) {
        pending_.erase(it);
        ReplyOpenDto(completion.dispatch_id, proto::file_chooser::OpenReply{false, {}});
        return;
    }

    auto &pending = it->second;
    const bool expect_dir = pending.mode == proto::file_chooser::Mode::SelectFolder;
    const bool allow_create = pending.mode == proto::file_chooser::Mode::SaveFile;
    const bool caller_can_write = pending.caller.HasCapability(PRISM_SVC_CAP_FS_WRITE);
    const bool want_write = pending.request_write && caller_can_write;

    std::set<std::string> seen;
    std::size_t issued = 0U;
    for (const auto &raw_path : completion.selected_paths) {
        if (issued >= pending.max_items) {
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

        proto::fs::MintGrant mint_req;
        mint_req.owner_client_id = pending.caller.client_id;
        mint_req.owner_app_id = pending.caller.app_id;
        mint_req.owner_pid = pending.caller.pid;
        mint_req.absolute_path = raw_path;
        mint_req.expect_directory = expect_dir;
        mint_req.writable = grant_writable;
        mint_req.allow_create = allow_create;

        const std::uint64_t fs_req_id = conn_.SendCall(
            proto::fs::kServiceId, static_cast<std::uint32_t>(proto::fs::Method::MintGrant),
            proto::EncodeDto(mint_req), static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));
        if (fs_req_id != 0U) {
            pending_mints_.emplace(fs_req_id, PendingMint{pending.proxy_req_id, target});
            ++pending.pending_mints;
            ++issued;
        }
    }

    if (pending.pending_mints == 0U) {
        FinishMinting(completion.dispatch_id);
    } else {
        conn_.Flush();
    }
}

void FileChooserProvider::FinishMinting(std::uint64_t proxy_req_id)
{
    const auto it = pending_.find(proxy_req_id);
    if (it == pending_.end()) {
        return;
    }

    const PendingChooser pending = std::move(it->second);
    pending_.erase(it);

    if (pending.minted_items.empty()) {
        ReplyOpenError(proxy_req_id, svc::Status::PermissionDenied,
                       "Selected file path could not be authorized");
        return;
    }

    const bool expect_dir = pending.mode == proto::file_chooser::Mode::SelectFolder;
    RememberLastDir(pending.caller.app_id, pending.last_selected, expect_dir);

    proto::file_chooser::OpenReply reply;
    reply.accepted = true;
    reply.items = std::move(pending.minted_items);
    ReplyOpenDto(proxy_req_id, reply);
}

std::size_t
FileChooserProvider::CountPendingForCaller(std::uint64_t caller_client_id) const noexcept
{
    std::size_t count = 0U;
    for (const auto &[id, item] : pending_) {
        (void)id;
        if (item.caller.client_id == caller_client_id) {
            ++count;
        }
    }
    return count;
}

bool FileChooserProvider::HasPendingParentWindow(std::string_view parent_window) const noexcept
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

void FileChooserProvider::RememberLastDir(const std::string &app_id,
                                          const std::filesystem::path &selected, bool is_directory)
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

void FileChooserProvider::ReplyOpenDto(std::uint64_t proxy_req_id,
                                       const proto::file_chooser::OpenReply &reply)
{
    const auto bytes = proto::EncodeDto(reply);
    conn_.SendReply(proxy_req_id, proto::file_chooser::kServiceId,
                    static_cast<std::uint32_t>(proto::file_chooser::Method::Open), svc::Status::Ok,
                    bytes, static_cast<std::uint8_t>(svc::FrameFlags::JsonDto), -1);
    conn_.Flush();
}

void FileChooserProvider::ReplyOpenError(std::uint64_t proxy_req_id, svc::Status status,
                                         std::string_view message)
{
    const proto::ErrorDetail detail{std::string(message)};
    const auto bytes = proto::EncodeDto(detail);
    conn_.SendReply(proxy_req_id, proto::file_chooser::kServiceId,
                    static_cast<std::uint32_t>(proto::file_chooser::Method::Open), status, bytes,
                    static_cast<std::uint8_t>(svc::FrameFlags::JsonDto), -1);
    conn_.Flush();
}

} // namespace prism::portal
