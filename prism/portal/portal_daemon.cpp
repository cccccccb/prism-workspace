#include "portal_daemon.hpp"

#include "file_chooser_helpers.hpp"
#include "sidebar_config.hpp"
#include "sidebar_providers.hpp"

#include "prism/lumen/compiler.hpp"
#include "prism/theme/compiler.hpp"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>

namespace prism::portal {

namespace {

struct WmThemeFieldDto {
    std::string id;
    std::string color_scheme;
    std::uint64_t generation{1};
};

struct WmStatusThemeReplyDto {
    WmThemeFieldDto theme;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(WmThemeFieldDto, id, color_scheme, generation)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(WmStatusThemeReplyDto, theme)

std::vector<std::uint8_t> ReadBinaryFile(const std::filesystem::path &path)
{
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        return {};
    }
    const std::streamoff size = in.tellg();
    if (size <= 0) {
        return {};
    }
    in.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    in.read(reinterpret_cast<char *>(bytes.data()), size);
    if (!in) {
        return {};
    }
    return bytes;
}

std::filesystem::path ResolveWmIpcSocket()
{
    if (const char *env = std::getenv("PRISMSOCK"); env && *env != '\0') {
        return std::filesystem::path(env);
    }
    if (const char *xdg = std::getenv("XDG_RUNTIME_DIR"); xdg && *xdg != '\0') {
        return std::filesystem::path(xdg) / "prism-ipc.sock";
    }
    return {};
}

bool QueryLiveWmTheme(WmThemeFieldDto &out)
{
    const std::filesystem::path sock_path = ResolveWmIpcSocket();
    if (sock_path.empty()) {
        return false;
    }

    const std::string path_str = sock_path.string();
    sockaddr_un addr{};
    if (path_str.size() >= sizeof(addr.sun_path)) {
        return false;
    }

    svc::ScopedFd fd(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));
    if (!fd) {
        return false;
    }

    timeval tv{};
    tv.tv_usec = 100000;
    ::setsockopt(fd.Get(), SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(fd.Get(), SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, path_str.c_str(), path_str.size() + 1U);
    if (::connect(fd.Get(), reinterpret_cast<const sockaddr *>(&addr), sizeof(addr)) != 0) {
        return false;
    }

    constexpr std::string_view kCmd = "status\n";
    if (::send(fd.Get(), kCmd.data(), kCmd.size(), MSG_NOSIGNAL) !=
        static_cast<ssize_t>(kCmd.size())) {
        return false;
    }

    std::string raw;
    std::array<char, 4096> buf{};
    while (raw.size() < 262144U) {
        const ssize_t n = ::recv(fd.Get(), buf.data(), buf.size(), 0);
        if (n <= 0) {
            break;
        }
        raw.append(buf.data(), static_cast<std::size_t>(n));
        if (raw.find('\n') != std::string::npos) {
            break;
        }
    }

    if (raw.empty()) {
        return false;
    }

    try {
        const auto parsed = nlohmann::json::parse(raw);
        const auto reply = parsed.get<WmStatusThemeReplyDto>();
        if (reply.theme.id.empty()) {
            return false;
        }
        out = reply.theme;
        return true;
    } catch (...) {
        return false;
    }
}

std::shared_ptr<const ir::CompiledPackageIR>
LoadIrAsset(const std::filesystem::path &pir_path, const std::filesystem::path &prism_source_path)
{
    std::error_code ec;
    if (!pir_path.empty() && std::filesystem::is_regular_file(pir_path, ec)) {
        const auto bytes = ReadBinaryFile(pir_path);
        if (!bytes.empty()) {
            try {
                auto decoded = ir::DecodePackageIR(bytes);
                return std::make_shared<const ir::CompiledPackageIR>(std::move(decoded));
            } catch (...) {
            }
        }
    }

    if (!prism_source_path.empty() && std::filesystem::is_regular_file(prism_source_path, ec)) {
        try {
            auto compiled = lumen::CompileFile(prism_source_path);
            return std::make_shared<const ir::CompiledPackageIR>(std::move(compiled.ir));
        } catch (...) {
        }
    }

    return nullptr;
}

} // namespace

PortalDaemon::PortalDaemon(PortalDaemonConfig config) : config_(std::move(config))
{
    if (config_.themes_root.empty()) {
        config_.themes_root = theme::DefaultThemeRoot();
    }
}

PortalDaemon::~PortalDaemon()
{
    Stop();
    active_choosers_.clear();
    active_dialogs_.clear();
    active_toasts_.clear();
    if (desktop_notify_) {
        desktop_notify_->CloseAll();
    }
    client_.Disconnect();
}

bool PortalDaemon::Initialize()
{
    const auto home_dir = ResolveHomeDirectory();
    const auto sidebar_cfg = LoadSidebarConfig(config_.sidebar_config_path, home_dir);
    RegisterDefaultSidebarProviders(sidebar_registry_, home_dir, sidebar_cfg);
    if (!LoadCompiledUi()) {
        return false;
    }
    desktop_notify_ = std::make_unique<NotifyDesktopWindow>(
        notify_desktop_ir_, std::bind_front(&PortalDaemon::HandleNotifyReport, this));
    return true;
}

bool PortalDaemon::LoadCompiledUi()
{
    chooser_ir_ = LoadIrAsset(config_.chooser_pir_path, config_.chooser_prism_source_path);
    dialog_ir_ = LoadIrAsset(config_.dialog_pir_path, config_.dialog_prism_source_path);
    notify_desktop_ir_ =
        LoadIrAsset(config_.notify_desktop_pir_path, config_.notify_desktop_prism_source_path);
    notify_toast_ir_ =
        LoadIrAsset(config_.notify_toast_pir_path, config_.notify_toast_prism_source_path);
    return chooser_ir_ != nullptr && dialog_ir_ != nullptr && notify_desktop_ir_ != nullptr &&
           notify_toast_ir_ != nullptr;
}

bool PortalDaemon::ConnectAndRegister()
{
    chooser_register_req_id_ = 0;
    chooser_subscribe_req_id_ = 0;
    dialog_register_req_id_ = 0;
    dialog_subscribe_req_id_ = 0;
    notify_register_req_id_ = 0;
    notify_subscribe_req_id_ = 0;

    client_.SetHandlers(std::bind_front(&PortalDaemon::OnServiceReply, this),
                        std::bind_front(&PortalDaemon::OnServiceEvent, this));

    if (!client_.Connect(config_.prismd_socket)) {
        return false;
    }

    const auto json_flag = static_cast<std::uint8_t>(svc::FrameFlags::JsonDto);

    const proto::file_chooser::RegisterProvider chooser_reg{"prism-portal", "1.0"};
    chooser_register_req_id_ =
        client_.SendCall(proto::file_chooser::kServiceId,
                         static_cast<std::uint32_t>(proto::file_chooser::Method::RegisterProvider),
                         proto::EncodeDto(chooser_reg), json_flag);
    chooser_subscribe_req_id_ = client_.SendSubscribe(
        proto::file_chooser::kServiceId,
        static_cast<std::uint32_t>(proto::file_chooser::Topic::Requests), {}, json_flag);

    const proto::dialog::RegisterProvider dialog_reg{"prism-portal", "1.0"};
    dialog_register_req_id_ =
        client_.SendCall(proto::dialog::kServiceId,
                         static_cast<std::uint32_t>(proto::dialog::Method::RegisterProvider),
                         proto::EncodeDto(dialog_reg), json_flag);
    dialog_subscribe_req_id_ = client_.SendSubscribe(
        proto::dialog::kServiceId, static_cast<std::uint32_t>(proto::dialog::Topic::Requests), {},
        json_flag);

    const proto::notify::RegisterProvider notify_reg{"prism-portal", "1.0"};
    notify_register_req_id_ =
        client_.SendCall(proto::notify::kServiceId,
                         static_cast<std::uint32_t>(proto::notify::Method::RegisterProvider),
                         proto::EncodeDto(notify_reg), json_flag);
    notify_subscribe_req_id_ = client_.SendSubscribe(
        proto::notify::kServiceId, static_cast<std::uint32_t>(proto::notify::Topic::Requests), {},
        json_flag);

    return chooser_register_req_id_ != 0U && chooser_subscribe_req_id_ != 0U &&
           dialog_register_req_id_ != 0U && dialog_subscribe_req_id_ != 0U &&
           notify_register_req_id_ != 0U && notify_subscribe_req_id_ != 0U && client_.Flush();
}

contracts::ThemeSnapshot PortalDaemon::ResolveActiveTheme() const
{
    std::string id = config_.theme_id.empty() ? std::string("glass") : config_.theme_id;
    std::string scheme = config_.color_scheme.empty() ? std::string("dark") : config_.color_scheme;
    std::uint64_t generation = 1;

    WmThemeFieldDto live;
    if (QueryLiveWmTheme(live)) {
        id = live.id;
        if (!live.color_scheme.empty()) {
            scheme = live.color_scheme;
        }
        generation = live.generation > 0 ? live.generation : 1;
    }

    try {
        return theme::LoadTheme(config_.themes_root, id, generation, scheme);
    } catch (...) {
        return theme::LoadTheme(theme::DefaultThemeRoot(), "glass", 1, "dark");
    }
}

void PortalDaemon::OnServiceReply(const svc::Frame &frame)
{
    if (frame.header.status_code == static_cast<std::uint32_t>(svc::Status::Ok)) {
        return;
    }

    const std::uint64_t req = frame.header.req_id;
    if (req == chooser_register_req_id_ || req == chooser_subscribe_req_id_ ||
        req == dialog_register_req_id_ || req == dialog_subscribe_req_id_ ||
        req == notify_register_req_id_ || req == notify_subscribe_req_id_) {
        std::cerr << "prism-portal: portal registration/subscription rejected (req=" << req
                  << ", status=" << frame.header.status_code << ")\n";
    }
}

void PortalDaemon::OnServiceEvent(const svc::Frame &frame)
{
    if (frame.header.service_id == static_cast<std::uint32_t>(proto::file_chooser::kServiceId)) {
        HandleFileChooserEvent(frame);
        return;
    }

    if (frame.header.service_id == static_cast<std::uint32_t>(proto::dialog::kServiceId)) {
        HandleDialogEvent(frame);
        return;
    }

    if (frame.header.service_id == static_cast<std::uint32_t>(proto::notify::kServiceId)) {
        HandleNotifyEvent(frame);
    }
}

void PortalDaemon::HandleFileChooserEvent(const svc::Frame &frame)
{
    if (frame.header.method_id !=
        static_cast<std::uint32_t>(proto::file_chooser::Topic::Requests)) {
        return;
    }

    proto::file_chooser::DispatchEvent ev;
    if (!proto::DecodeDto(frame.payload, ev) || ev.dispatch_id == 0U) {
        return;
    }

    if (ev.kind == "open") {
        HandleChooserOpenRequest(ev);
    } else if (ev.kind == "cancel") {
        HandleChooserCancelRequest(ev.dispatch_id);
    }
}

void PortalDaemon::HandleDialogEvent(const svc::Frame &frame)
{
    if (frame.header.method_id != static_cast<std::uint32_t>(proto::dialog::Topic::Requests)) {
        return;
    }

    proto::dialog::DispatchEvent ev;
    if (!proto::DecodeDto(frame.payload, ev) || ev.dispatch_id == 0U) {
        return;
    }

    if (ev.kind == "show") {
        HandleDialogShowRequest(ev);
    } else if (ev.kind == "cancel") {
        HandleDialogCancelRequest(ev.dispatch_id);
    }
}

void PortalDaemon::HandleNotifyEvent(const svc::Frame &frame)
{
    if (frame.header.method_id != static_cast<std::uint32_t>(proto::notify::Topic::Requests)) {
        return;
    }

    proto::notify::DispatchEvent ev;
    if (!proto::DecodeDto(frame.payload, ev) || ev.notification_id == 0U) {
        return;
    }

    if (ev.kind == "send") {
        HandleNotifySendRequest(ev);
    } else if (ev.kind == "close") {
        HandleNotifyCloseRequest(ev.notification_id);
    }
}

void PortalDaemon::HandleChooserOpenRequest(const proto::file_chooser::DispatchEvent &event)
{
    if (active_choosers_.contains(event.dispatch_id)) {
        return;
    }

    sidebar_registry_.RefreshAll();

    PortalWindowConfig win_cfg;
    win_cfg.wayland_display = config_.wayland_display;
    win_cfg.font_path = config_.font_path;
    win_cfg.theme = ResolveActiveTheme();

    auto win = std::make_unique<FileChooserWindow>(
        event.dispatch_id, event, sidebar_registry_, chooser_ir_, win_cfg,
        std::bind_front(&PortalDaemon::HandleChooserCompletion, this));

    if (!win->Open()) {
        HandleChooserCompletion({event.dispatch_id, false, {}});
        return;
    }

    active_choosers_.emplace(event.dispatch_id, std::move(win));
}

void PortalDaemon::HandleChooserCancelRequest(std::uint64_t dispatch_id)
{
    const auto it = active_choosers_.find(dispatch_id);
    if (it != active_choosers_.end()) {
        it->second->Close();
        active_choosers_.erase(it);
    }
}

void PortalDaemon::HandleChooserCompletion(FileChooserCompletion completion)
{
    if (!client_.Connected()) {
        return;
    }

    proto::file_chooser::Complete req;
    req.dispatch_id = completion.dispatch_id;
    req.accepted = completion.accepted;
    req.selected_paths = std::move(completion.selected_paths);

    const auto bytes = proto::EncodeDto(req);
    client_.SendCall(proto::file_chooser::kServiceId,
                     static_cast<std::uint32_t>(proto::file_chooser::Method::Complete), bytes,
                     static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));
    client_.Flush();
}

void PortalDaemon::HandleDialogShowRequest(const proto::dialog::DispatchEvent &event)
{
    if (active_dialogs_.contains(event.dispatch_id)) {
        return;
    }

    PortalWindowConfig win_cfg;
    win_cfg.wayland_display = config_.wayland_display;
    win_cfg.font_path = config_.font_path;
    win_cfg.theme = ResolveActiveTheme();

    auto win = std::make_unique<DialogWindow>(
        event.dispatch_id, event, dialog_ir_, win_cfg,
        std::bind_front(&PortalDaemon::HandleDialogCompletion, this));

    if (!win->Open()) {
        HandleDialogCompletion({event.dispatch_id, true, {}, {}, {}});
        return;
    }

    active_dialogs_.emplace(event.dispatch_id, std::move(win));
}

void PortalDaemon::HandleDialogCancelRequest(std::uint64_t dispatch_id)
{
    const auto it = active_dialogs_.find(dispatch_id);
    if (it != active_dialogs_.end()) {
        it->second->Close();
        active_dialogs_.erase(it);
    }
}

void PortalDaemon::HandleDialogCompletion(DialogCompletion completion)
{
    if (!client_.Connected()) {
        return;
    }

    proto::dialog::Complete req;
    req.dispatch_id = completion.dispatch_id;
    req.dismissed = completion.dismissed;
    req.action_id = std::move(completion.action_id);
    req.field_values = std::move(completion.field_values);
    req.checkbox_values = std::move(completion.checkbox_values);

    const auto bytes = proto::EncodeDto(req);
    client_.SendCall(proto::dialog::kServiceId,
                     static_cast<std::uint32_t>(proto::dialog::Method::Complete), bytes,
                     static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));
    client_.Flush();
}

void PortalDaemon::HandleNotifySendRequest(const proto::notify::DispatchEvent &event)
{
    PortalWindowConfig win_cfg;
    win_cfg.wayland_display = config_.wayland_display;
    win_cfg.font_path = config_.font_path;
    win_cfg.theme = ResolveActiveTheme();

    NotifyEntry entry = BuildNotifyEntry(event);
    const auto scope = static_cast<proto::notify::Scope>(event.request.scope);
    if (scope == proto::notify::Scope::Desktop || entry.parent_window.empty()) {
        if (!desktop_notify_ || !desktop_notify_->Push(std::move(entry), win_cfg)) {
            HandleNotifyReport(NotifyReport{
                event.notification_id, "closed", {}, proto::notify::CloseReason::Dismissed});
        }
        return;
    }

    // Window scope: replace any existing toast anchored to the same parent window.
    for (auto it = active_toasts_.begin(); it != active_toasts_.end();) {
        if (it->second && it->second->ParentWindow() == entry.parent_window) {
            const std::uint64_t replaced_id = it->first;
            it->second->Close();
            it = active_toasts_.erase(it);
            HandleNotifyReport(
                NotifyReport{replaced_id, "closed", {}, proto::notify::CloseReason::Replaced});
        } else {
            ++it;
        }
    }

    auto toast = std::make_unique<NotifyToastWindow>(
        std::move(entry), notify_toast_ir_, win_cfg,
        std::bind_front(&PortalDaemon::HandleNotifyReport, this));
    if (!toast->Open()) {
        HandleNotifyReport(NotifyReport{
            event.notification_id, "closed", {}, proto::notify::CloseReason::Dismissed});
        return;
    }

    active_toasts_.emplace(event.notification_id, std::move(toast));
}

void PortalDaemon::HandleNotifyCloseRequest(std::uint64_t notification_id)
{
    if (desktop_notify_) {
        desktop_notify_->CloseById(notification_id);
    }
    const auto it = active_toasts_.find(notification_id);
    if (it != active_toasts_.end()) {
        it->second->Close();
        active_toasts_.erase(it);
    }
}

void PortalDaemon::HandleNotifyReport(NotifyReport report)
{
    if (!client_.Connected()) {
        return;
    }

    proto::notify::ReportEvent req;
    req.notification_id = report.notification_id;
    req.kind = std::move(report.kind);
    req.action_id = std::move(report.action_id);
    req.close_reason = static_cast<std::uint8_t>(report.close_reason);

    const auto bytes = proto::EncodeDto(req);
    client_.SendCall(proto::notify::kServiceId,
                     static_cast<std::uint32_t>(proto::notify::Method::ReportEvent), bytes,
                     static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));
    client_.Flush();
}

void PortalDaemon::PumpActiveWindows()
{
    std::vector<std::uint64_t> chooser_ids;
    chooser_ids.reserve(active_choosers_.size());
    for (const auto &[id, win] : active_choosers_) {
        (void)win;
        chooser_ids.push_back(id);
    }
    for (const std::uint64_t id : chooser_ids) {
        const auto it = active_choosers_.find(id);
        if (it != active_choosers_.end() && it->second) {
            it->second->Pump();
        }
    }

    std::vector<std::uint64_t> dialog_ids;
    dialog_ids.reserve(active_dialogs_.size());
    for (const auto &[id, win] : active_dialogs_) {
        (void)win;
        dialog_ids.push_back(id);
    }
    for (const std::uint64_t id : dialog_ids) {
        const auto it = active_dialogs_.find(id);
        if (it != active_dialogs_.end() && it->second) {
            it->second->Pump();
        }
    }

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

void PortalDaemon::ReapFinishedWindows()
{
    for (auto it = active_choosers_.begin(); it != active_choosers_.end();) {
        if (!it->second || it->second->Finished()) {
            it = active_choosers_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = active_dialogs_.begin(); it != active_dialogs_.end();) {
        if (!it->second || it->second->Finished()) {
            it = active_dialogs_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = active_toasts_.begin(); it != active_toasts_.end();) {
        if (!it->second || it->second->Finished()) {
            it = active_toasts_.erase(it);
        } else {
            ++it;
        }
    }
}

int PortalDaemon::Run()
{
    running_.store(true);

    while (running_.load()) {
        if (!client_.Connected()) {
            if (!ConnectAndRegister()) {
                ::usleep(150000);
                continue;
            }
        }

        std::vector<pollfd> fds;
        fds.reserve(
            6U + (active_choosers_.size() + active_dialogs_.size() + active_toasts_.size()) * 2U);
        const int svc_fd = client_.Fd();
        if (svc_fd >= 0) {
            const short ev = static_cast<short>(POLLIN | (client_.HasPendingWrite() ? POLLOUT : 0));
            fds.push_back({svc_fd, ev, 0});
        }
        sidebar_registry_.CollectWatchFds(fds);
        for (const auto &[id, win] : active_choosers_) {
            (void)id;
            if (win) {
                win->CollectWakeFds(fds);
            }
        }
        for (const auto &[id, win] : active_dialogs_) {
            (void)id;
            if (win) {
                win->CollectWakeFds(fds);
            }
        }
        if (desktop_notify_ && desktop_notify_->Active()) {
            desktop_notify_->CollectWakeFds(fds);
        }
        for (const auto &[id, win] : active_toasts_) {
            (void)id;
            if (win) {
                win->CollectWakeFds(fds);
            }
        }

        const bool any_active = !active_choosers_.empty() || !active_dialogs_.empty() ||
                                !active_toasts_.empty() ||
                                (desktop_notify_ && desktop_notify_->Active());
        const int timeout_ms = any_active ? 16 : 250;
        const int ready = ::poll(fds.data(), fds.size(), timeout_ms);
        if (ready < 0 && errno != EINTR) {
            break;
        }

        if (ready > 0 && sidebar_registry_.HandleWatchEvents(fds)) {
            for (const auto &[id, win] : active_choosers_) {
                (void)id;
                if (win) {
                    win->OnSidebarUpdated();
                }
            }
        }

        if (client_.Connected() && !client_.Pump(0)) {
            client_.Disconnect();
            active_choosers_.clear();
            active_dialogs_.clear();
            active_toasts_.clear();
            if (desktop_notify_) {
                desktop_notify_->CloseAll();
            }
            continue;
        }

        PumpActiveWindows();
        ReapFinishedWindows();
    }

    active_choosers_.clear();
    active_dialogs_.clear();
    active_toasts_.clear();
    if (desktop_notify_) {
        desktop_notify_->CloseAll();
    }
    client_.Disconnect();
    return 0;
}

void PortalDaemon::Stop() noexcept
{
    running_.store(false);
}

} // namespace prism::portal
