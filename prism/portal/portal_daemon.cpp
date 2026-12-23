#include "portal_daemon.hpp"

#include "file_chooser_helpers.hpp"
#include "sidebar_config.hpp"
#include "sidebar_providers.hpp"

#include "prism/lumen/compiler.hpp"
#include "prism/protocols/dialog_descriptor.hpp"
#include "prism/protocols/file_chooser_descriptor.hpp"
#include "prism/protocols/notify_descriptor.hpp"
#include "prism/theme/compiler.hpp"

#include <array>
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

PortalDaemon::PortalDaemon(PortalDaemonConfig config)
    : config_(std::move(config)), provider_host_(client_)
{
    if (config_.themes_root.empty()) {
        config_.themes_root = theme::DefaultThemeRoot();
    }
}

PortalDaemon::~PortalDaemon()
{
    Stop();
    ClearAllProviders();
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

    auto win_cfg_fn = std::bind_front(&PortalDaemon::BuildWindowConfig, this);
    chooser_provider_ =
        std::make_unique<FileChooserProvider>(client_, sidebar_registry_, chooser_ir_, win_cfg_fn);
    dialog_provider_ = std::make_unique<DialogProvider>(client_, dialog_ir_, win_cfg_fn);
    notify_provider_ = std::make_unique<NotifyProvider>(client_, provider_host_, notify_desktop_ir_,
                                                        notify_toast_ir_, win_cfg_fn);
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
    dialog_register_req_id_ = 0;
    notify_register_req_id_ = 0;

    client_.SetHandlers(std::bind_front(&PortalDaemon::OnServiceReply, this),
                        std::bind_front(&PortalDaemon::OnServiceEvent, this));

    if (!client_.Connect(config_.prismd_socket)) {
        return false;
    }

    chooser_register_req_id_ = provider_host_.RegisterService(
        proto::file_chooser::BuildRegisterServiceRequest(), chooser_provider_.get());
    dialog_register_req_id_ = provider_host_.RegisterService(
        proto::dialog::BuildRegisterServiceRequest(), dialog_provider_.get());
    notify_register_req_id_ = provider_host_.RegisterService(
        proto::notify::BuildRegisterServiceRequest(), notify_provider_.get());

    const bool ok = chooser_register_req_id_ != 0U && dialog_register_req_id_ != 0U &&
                    notify_register_req_id_ != 0U && client_.Flush();
    if (ok && notify_provider_) {
        notify_provider_->OnConnected();
    }
    return ok;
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
        const auto roots = theme::DefaultThemeSearchRoots(config_.themes_root);
        return theme::LoadThemeFromRoots(roots, id, generation, scheme);
    } catch (...) {
        return theme::LoadThemeFromRoots(theme::DefaultThemeSearchRoots(config_.themes_root),
                                         "glass", 1, "dark");
    }
}

PortalWindowConfig PortalDaemon::BuildWindowConfig() const
{
    PortalWindowConfig cfg;
    cfg.wayland_display = config_.wayland_display;
    cfg.font_path = config_.font_path;
    cfg.theme = ResolveActiveTheme();
    return cfg;
}

void PortalDaemon::OnServiceReply(const svc::Frame &frame)
{
    if (chooser_provider_ && chooser_provider_->HandleServiceReply(frame)) {
        return;
    }
    if (notify_provider_ && notify_provider_->HandleServiceReply(frame)) {
        return;
    }

    if (frame.header.status_code == static_cast<std::uint32_t>(svc::Status::Ok)) {
        return;
    }

    const std::uint64_t req = frame.header.req_id;
    if (req == chooser_register_req_id_ || req == dialog_register_req_id_ ||
        req == notify_register_req_id_) {
        std::cerr << "prism-portal: dynamic service registration rejected (req=" << req
                  << ", status=" << frame.header.status_code << ")\n";
    }
}

void PortalDaemon::OnServiceEvent(const svc::Frame &frame)
{
    if (notify_provider_) {
        (void)notify_provider_->HandleServiceEvent(frame);
    }
}

void PortalDaemon::ClearAllProviders()
{
    if (chooser_provider_) {
        chooser_provider_->ClearAll();
    }
    if (dialog_provider_) {
        dialog_provider_->ClearAll();
    }
    if (notify_provider_) {
        notify_provider_->ClearAll();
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
        fds.reserve(16U);
        const int svc_fd = client_.Fd();
        if (svc_fd >= 0) {
            const short ev = static_cast<short>(POLLIN | (client_.HasPendingWrite() ? POLLOUT : 0));
            fds.push_back({svc_fd, ev, 0});
        }
        sidebar_registry_.CollectWatchFds(fds);
        if (chooser_provider_) {
            chooser_provider_->CollectWakeFds(fds);
        }
        if (dialog_provider_) {
            dialog_provider_->CollectWakeFds(fds);
        }
        if (notify_provider_) {
            notify_provider_->CollectWakeFds(fds);
        }

        const bool any_active = (chooser_provider_ && chooser_provider_->HasActiveWindows()) ||
                                (dialog_provider_ && dialog_provider_->HasActiveWindows()) ||
                                (notify_provider_ && notify_provider_->HasActiveWindows());
        const int timeout_ms = any_active ? 16 : 250;
        const int ready = ::poll(fds.data(), fds.size(), timeout_ms);
        if (ready < 0 && errno != EINTR) {
            break;
        }

        if (ready > 0 && sidebar_registry_.HandleWatchEvents(fds) && chooser_provider_) {
            chooser_provider_->OnSidebarUpdated();
        }

        if (client_.Connected() && !client_.Pump(0)) {
            client_.Disconnect();
            ClearAllProviders();
            continue;
        }

        if (chooser_provider_) {
            chooser_provider_->PumpWindows();
            chooser_provider_->ReapFinished();
        }
        if (dialog_provider_) {
            dialog_provider_->PumpWindows();
            dialog_provider_->ReapFinished();
        }
        if (notify_provider_) {
            notify_provider_->PumpWindows();
            notify_provider_->ReapFinished();
        }
    }

    ClearAllProviders();
    client_.Disconnect();
    return 0;
}

void PortalDaemon::Stop() noexcept
{
    running_.store(false);
}

} // namespace prism::portal
