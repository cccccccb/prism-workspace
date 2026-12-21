#include "picker_daemon.hpp"

#include "picker_helpers.hpp"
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

namespace prism::file_picker {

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

} // namespace

PickerDaemon::PickerDaemon(PickerDaemonConfig config) : config_(std::move(config))
{
    if (config_.themes_root.empty()) {
        config_.themes_root = theme::DefaultThemeRoot();
    }
}

PickerDaemon::~PickerDaemon()
{
    Stop();
    active_windows_.clear();
    client_.Disconnect();
}

bool PickerDaemon::Initialize()
{
    const auto home_dir = ResolveHomeDirectory();
    const auto sidebar_cfg = LoadSidebarConfig(config_.sidebar_config_path, home_dir);
    RegisterDefaultSidebarProviders(sidebar_registry_, home_dir, sidebar_cfg);
    return LoadCompiledUi();
}

bool PickerDaemon::LoadCompiledUi()
{
    std::error_code ec;
    if (!config_.pir_path.empty() && std::filesystem::is_regular_file(config_.pir_path, ec)) {
        const auto bytes = ReadBinaryFile(config_.pir_path);
        if (!bytes.empty()) {
            try {
                auto decoded = ir::DecodePackageIR(bytes);
                ir_ = std::make_shared<const ir::CompiledPackageIR>(std::move(decoded));
                return true;
            } catch (...) {
            }
        }
    }

    if (!config_.prism_source_path.empty() &&
        std::filesystem::is_regular_file(config_.prism_source_path, ec)) {
        try {
            auto compiled = lumen::CompileFile(config_.prism_source_path);
            ir_ = std::make_shared<const ir::CompiledPackageIR>(std::move(compiled.ir));
            return true;
        } catch (...) {
        }
    }

    return false;
}

bool PickerDaemon::ConnectAndRegister()
{
    registered_ = false;
    subscribed_ = false;
    register_req_id_ = 0;
    subscribe_req_id_ = 0;

    client_.SetHandlers(std::bind_front(&PickerDaemon::OnServiceReply, this),
                        std::bind_front(&PickerDaemon::OnServiceEvent, this));

    if (!client_.Connect(config_.prismd_socket)) {
        return false;
    }

    const proto::file_chooser::RegisterProvider reg_req{"prism-file-picker", "1.0"};
    const auto reg_bytes = proto::EncodeDto(reg_req);
    register_req_id_ =
        client_.SendCall(proto::file_chooser::kServiceId,
                         static_cast<std::uint32_t>(proto::file_chooser::Method::RegisterProvider),
                         reg_bytes, static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));

    subscribe_req_id_ =
        client_.SendSubscribe(proto::file_chooser::kServiceId,
                              static_cast<std::uint32_t>(proto::file_chooser::Topic::Requests), {},
                              static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));

    return register_req_id_ != 0U && subscribe_req_id_ != 0U && client_.Flush();
}

contracts::ThemeSnapshot PickerDaemon::ResolveActiveTheme() const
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

void PickerDaemon::OnServiceReply(const svc::Frame &frame)
{
    if (frame.header.req_id == register_req_id_) {
        registered_ = (frame.header.status_code == static_cast<std::uint32_t>(svc::Status::Ok));
        if (!registered_) {
            std::cerr << "prism-file-picker: provider registration rejected (status="
                      << frame.header.status_code << ")\n";
        }
        return;
    }

    if (frame.header.req_id == subscribe_req_id_) {
        subscribed_ = (frame.header.status_code == static_cast<std::uint32_t>(svc::Status::Ok));
        if (!subscribed_) {
            std::cerr << "prism-file-picker: request topic subscription rejected (status="
                      << frame.header.status_code << ")\n";
        }
    }
}

void PickerDaemon::OnServiceEvent(const svc::Frame &frame)
{
    if (frame.header.service_id != static_cast<std::uint32_t>(proto::file_chooser::kServiceId) ||
        frame.header.method_id !=
            static_cast<std::uint32_t>(proto::file_chooser::Topic::Requests)) {
        return;
    }

    proto::file_chooser::DispatchEvent ev;
    if (!proto::DecodeDto(frame.payload, ev) || ev.dispatch_id == 0U) {
        return;
    }

    if (ev.kind == "open") {
        HandleOpenRequest(ev);
    } else if (ev.kind == "cancel") {
        HandleCancelRequest(ev.dispatch_id);
    }
}

void PickerDaemon::HandleOpenRequest(const proto::file_chooser::DispatchEvent &event)
{
    if (active_windows_.contains(event.dispatch_id)) {
        return;
    }

    sidebar_registry_.RefreshAll();

    PickerWindowConfig win_cfg;
    win_cfg.wayland_display = config_.wayland_display;
    win_cfg.font_path = config_.font_path;
    win_cfg.theme = ResolveActiveTheme();

    auto win = std::make_unique<PickerWindow>(
        event.dispatch_id, event, sidebar_registry_, ir_, win_cfg,
        std::bind_front(&PickerDaemon::HandleWindowCompletion, this));

    if (!win->Open()) {
        HandleWindowCompletion({event.dispatch_id, false, {}});
        return;
    }

    active_windows_.emplace(event.dispatch_id, std::move(win));
}

void PickerDaemon::HandleCancelRequest(std::uint64_t dispatch_id)
{
    const auto it = active_windows_.find(dispatch_id);
    if (it != active_windows_.end()) {
        it->second->Close();
        active_windows_.erase(it);
    }
}

void PickerDaemon::HandleWindowCompletion(PickerCompletion completion)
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

void PickerDaemon::ReapFinishedWindows()
{
    for (auto it = active_windows_.begin(); it != active_windows_.end();) {
        if (!it->second || it->second->Finished()) {
            it = active_windows_.erase(it);
        } else {
            ++it;
        }
    }
}

int PickerDaemon::Run()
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
        fds.reserve(4U + active_windows_.size() * 2U);
        const int svc_fd = client_.Fd();
        if (svc_fd >= 0) {
            const short ev = static_cast<short>(POLLIN | (client_.HasPendingWrite() ? POLLOUT : 0));
            fds.push_back({svc_fd, ev, 0});
        }
        sidebar_registry_.CollectWatchFds(fds);
        for (const auto &[id, win] : active_windows_) {
            (void)id;
            if (win) {
                win->CollectWakeFds(fds);
            }
        }

        const int timeout_ms = active_windows_.empty() ? 250 : 16;
        const int ready = ::poll(fds.data(), fds.size(), timeout_ms);
        if (ready < 0 && errno != EINTR) {
            break;
        }

        if (ready > 0 && sidebar_registry_.HandleWatchEvents(fds)) {
            for (const auto &[id, win] : active_windows_) {
                (void)id;
                if (win) {
                    win->OnSidebarUpdated();
                }
            }
        }

        if (client_.Connected() && !client_.Pump(0)) {
            client_.Disconnect();
            active_windows_.clear();
            continue;
        }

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
        ReapFinishedWindows();
    }

    active_windows_.clear();
    client_.Disconnect();
    return 0;
}

void PickerDaemon::Stop() noexcept
{
    running_.store(false);
}

} // namespace prism::file_picker
