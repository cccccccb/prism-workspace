#include "daemon_server.hpp"

#include <array>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <utility>

namespace prism::svc {

namespace {

constexpr int kMaxEpollEvents = 32;

static bool AddEpollFd(int epoll_fd, int fd, std::uint32_t events) noexcept
{
    epoll_event ev{};
    ev.events = events;
    ev.data.fd = fd;
    return ::epoll_ctl(epoll_fd, EPOLL_CTL_ADD, fd, &ev) == 0;
}

static void ModEpollFd(int epoll_fd, int fd, std::uint32_t events) noexcept
{
    epoll_event ev{};
    ev.events = events;
    ev.data.fd = fd;
    ::epoll_ctl(epoll_fd, EPOLL_CTL_MOD, fd, &ev);
}

static void DelEpollFd(int epoll_fd, int fd) noexcept
{
    ::epoll_ctl(epoll_fd, EPOLL_CTL_DEL, fd, nullptr);
}

static std::filesystem::path ResolveDefaultDataDir(const std::filesystem::path &socket_path)
{
    if (const char *xdg_data = std::getenv("XDG_DATA_HOME"); xdg_data && xdg_data[0] != '\0') {
        const std::filesystem::path base(xdg_data);
        if (base.is_absolute()) {
            return base / "prism" / "prismd";
        }
    }

    if (const char *home = std::getenv("HOME"); home && home[0] != '\0') {
        const std::filesystem::path base(home);
        if (base.is_absolute()) {
            return base / ".local" / "share" / "prism" / "prismd";
        }
    }

    return socket_path.parent_path() / "prismd-data";
}

} // namespace

PrismDaemon::PrismDaemon(DaemonConfig config)
    : config_(std::move(config)), workers_(config_.worker_threads),
      session_grants_(std::make_shared<SessionGrantStore>())
{
    if (config_.socket_path.empty()) {
        config_.socket_path = ResolveDefaultSocketPath();
    }

    if (config_.data_dir.empty()) {
        config_.data_dir = ResolveDefaultDataDir(config_.socket_path);
    }

    auto broker = std::make_unique<BrokerService>(
        policy_, ContextBinder{this}, WorkerRegisterAdapter{this}, WorkerRevokeAdapter{this},
        ServiceRegisterAdapter{this}, ServiceUnregisterAdapter{this});
    broker_service_ = broker.get();
    RegisterModule(std::move(broker));
}

PrismDaemon::~PrismDaemon()
{
    Stop();
    clients_.clear();
    fd_to_client_.clear();

    if (listen_fd_) {
        listen_fd_.Reset();
        std::error_code ec;
        std::filesystem::remove(config_.socket_path, ec);
    }
}

void PrismDaemon::RegisterModule(std::unique_ptr<IServiceModule> module)
{
    if (!module) {
        return;
    }

    const ServiceDescriptor desc = module->Descriptor();
    policy_.RegisterService(desc);
    modules_[static_cast<std::uint32_t>(desc.id)] = std::move(module);
}

void PrismDaemon::RegisterCoreModules()
{
    RegisterModule(CreateSettingsService(config_.data_dir / "settings.db"));
    RegisterModule(CreateFsService(config_.data_dir / "sandbox", session_grants_));
    RegisterModule(CreateSystemService());
    RegisterModule(CreateAppsService(config_.app_roots, DynamicForwardAdapter{this}));
    RegisterModule(CreateFontsService());
    RegisterModule(CreateShellService());
    RegisterModule(CreateShortcutsService(config_.data_dir / "shortcuts.db"));
}

bool PrismDaemon::Start()
{
    std::error_code ec;
    if (!config_.data_dir.empty()) {
        std::filesystem::create_directories(config_.data_dir, ec);
    }
    if (config_.socket_path.has_parent_path()) {
        std::filesystem::create_directories(config_.socket_path.parent_path(), ec);
    }

    std::filesystem::remove(config_.socket_path, ec);

    const std::string path_str = config_.socket_path.string();
    sockaddr_un addr{};
    if (path_str.empty() || path_str.size() >= sizeof(addr.sun_path)) {
        return false;
    }

    ScopedFd sock(::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
    if (!sock) {
        return false;
    }

    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, path_str.c_str(), path_str.size() + 1);

    if (::bind(sock.Get(), reinterpret_cast<const sockaddr *>(&addr), sizeof(addr)) != 0) {
        return false;
    }

    (void)::chmod(path_str.c_str(), 0600);

    if (::listen(sock.Get(), 32) != 0) {
        return false;
    }

    ScopedFd ep(::epoll_create1(EPOLL_CLOEXEC));
    ScopedFd shut(::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC));
    if (!ep || !shut) {
        return false;
    }

    if (!AddEpollFd(ep.Get(), sock.Get(), EPOLLIN) ||
        !AddEpollFd(ep.Get(), workers_.CompletionFd(), EPOLLIN) ||
        !AddEpollFd(ep.Get(), shut.Get(), EPOLLIN)) {
        return false;
    }

    listen_fd_ = std::move(sock);
    epoll_fd_ = std::move(ep);
    shutdown_fd_ = std::move(shut);
    running_.store(true);
    return true;
}

void PrismDaemon::Run()
{
    std::array<epoll_event, kMaxEpollEvents> events{};

    while (running_.load()) {
        const int ready = ::epoll_wait(epoll_fd_.Get(), events.data(), kMaxEpollEvents, 250);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }

        for (int i = 0; i < ready; ++i) {
            const int fd = events[static_cast<std::size_t>(i)].data.fd;
            const std::uint32_t mask = events[static_cast<std::size_t>(i)].events;

            if (fd == shutdown_fd_.Get()) {
                std::uint64_t val = 0;
                const ssize_t ignored = ::read(shutdown_fd_.Get(), &val, sizeof(val));
                (void)ignored;
                running_.store(false);
                break;
            }

            if (fd == listen_fd_.Get()) {
                AcceptClients();
                continue;
            }

            if (fd == workers_.CompletionFd()) {
                workers_.DrainCompletions();
                continue;
            }

            const auto it = fd_to_client_.find(fd);
            if (it != fd_to_client_.end()) {
                HandleClientEvent(it->second, mask);
            }
        }
    }
}

void PrismDaemon::Stop() noexcept
{
    running_.store(false);
    if (shutdown_fd_) {
        const std::uint64_t one = 1;
        const ssize_t ignored = ::write(shutdown_fd_.Get(), &one, sizeof(one));
        (void)ignored;
    }
}

void PrismDaemon::Reply(ClientId client_id, std::uint64_t req_id, ServiceId service_id,
                        std::uint32_t method_id, Status status, std::vector<std::uint8_t> payload,
                        std::uint8_t flags, int attached_fd)
{
    const auto it = clients_.find(client_id);
    if (it == clients_.end()) {
        return;
    }

    Frame frame;
    frame.header.msg_type = static_cast<std::uint8_t>(MsgType::Reply);
    frame.header.flags = flags;
    frame.header.req_id = req_id;
    frame.header.service_id = static_cast<std::uint32_t>(service_id);
    frame.header.method_id = method_id;
    frame.header.status_code = static_cast<std::uint32_t>(status);
    frame.payload = std::move(payload);
    frame.attached_fd = attached_fd;

    auto &session = *it->second;
    if (!session.conn->QueueFrame(frame) || !session.conn->FlushWrites()) {
        RemoveClient(client_id);
        return;
    }

    UpdateClientEpoll(session);
}

void PrismDaemon::EmitEvent(ClientId client_id, std::uint64_t sub_id, ServiceId service_id,
                            std::uint32_t topic_id, std::vector<std::uint8_t> payload,
                            std::uint8_t flags, int attached_fd)
{
    const auto it = clients_.find(client_id);
    if (it == clients_.end()) {
        return;
    }

    Frame frame;
    frame.header.msg_type = static_cast<std::uint8_t>(MsgType::Event);
    frame.header.flags = flags;
    frame.header.req_id = sub_id;
    frame.header.service_id = static_cast<std::uint32_t>(service_id);
    frame.header.method_id = topic_id;
    frame.header.status_code = static_cast<std::uint32_t>(Status::Ok);
    frame.payload = std::move(payload);
    frame.attached_fd = attached_fd;

    auto &session = *it->second;
    if (!session.conn->QueueFrame(frame) || !session.conn->FlushWrites()) {
        RemoveClient(client_id);
        return;
    }

    UpdateClientEpoll(session);
}

void PrismDaemon::AcceptClients()
{
    while (true) {
        ScopedFd client_fd(
            ::accept4(listen_fd_.Get(), nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC));
        if (!client_fd) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }

        auto session = std::make_unique<ClientSession>();
        session->id = next_client_id_++;
        QueryPeerCredentials(client_fd.Get(), session->peer.pid, session->peer.uid,
                             session->peer.gid);
        const auto peer_exe = ReadProcessExePath(session->peer.pid);
        session->proc_start_ticks = ReadProcessStartTicks(session->peer.pid).value_or(0);
        session->trust_tier = ClassifyPeerTrust(
            session->peer.uid, ::getuid(), peer_exe, config_.trusted_authority_binaries,
            config_.trusted_dev_binaries, config_.trusted_portal_binaries,
            config_.trusted_shell_plugin_binaries, config_.trusted_compositor_binaries);
        BindAuthoritativeWorker(*session);
        if (!session->authoritative && session->trust_tier == PeerTrustTier::TrustedCompositor) {
            session->peer.app_id = "prism.wm";
            session->peer.capabilities = {
                PRISM_SVC_CAP_SHORTCUTS_COMPOSITOR, PRISM_SVC_CAP_SHORTCUTS_SYSTEM,
                PRISM_SVC_CAP_SHORTCUTS_BIND, PRISM_SVC_CAP_SHORTCUTS_READ};
            session->peer.privileged = false;
            session->authoritative = true;
            session->context_locked = true;
        } else if (!session->authoritative && session->trust_tier == PeerTrustTier::TrustedPortal) {
            session->peer.app_id = "prism.portal";
            session->peer.capabilities = {
                PRISM_SVC_CAP_SERVICE_REGISTER_SYSTEM, PRISM_SVC_CAP_FS_GRANT_MINT,
                PRISM_SVC_CAP_SHELL_PROVIDE,           PRISM_SVC_CAP_SETTINGS_READ,
                PRISM_SVC_CAP_SETTINGS_WRITE,          PRISM_SVC_CAP_SYSTEM_SETTINGS_WRITE};
            session->peer.privileged = false;
            session->authoritative = true;
            session->context_locked = true;
        } else if (!session->authoritative &&
                   session->trust_tier == PeerTrustTier::TrustedShellPlugin) {
            session->peer.app_id = "prism.shell_plugins";
            session->peer.capabilities = {
                PRISM_SVC_CAP_SHELL_PROVIDE,         PRISM_SVC_CAP_SYSTEM_INFO,
                PRISM_SVC_CAP_SETTINGS_READ,         PRISM_SVC_CAP_SETTINGS_WRITE,
                PRISM_SVC_CAP_SYSTEM_SETTINGS_WRITE, PRISM_SVC_CAP_APPS_LAUNCH,
                PRISM_SVC_CAP_AUDIO_CONTROL,         PRISM_SVC_CAP_SHORTCUTS_SYSTEM,
                PRISM_SVC_CAP_SHORTCUTS_BIND,        PRISM_SVC_CAP_SHORTCUTS_READ};
            session->peer.privileged = false;
            session->authoritative = true;
            session->context_locked = true;
        } else if (!session->authoritative &&
                   session->trust_tier == PeerTrustTier::TrustedAuthority) {
            session->peer.app_id = "prism.launcher";
            session->peer.capabilities = {PRISM_SVC_CAP_SERVICE_REGISTER_SYSTEM};
            session->peer.privileged = false;
        }

        const int raw_fd = client_fd.Get();
        session->conn = std::make_unique<UdsConnection>(std::move(client_fd));

        if (!AddEpollFd(epoll_fd_.Get(), raw_fd, EPOLLIN | EPOLLRDHUP)) {
            continue;
        }

        const ClientId id = session->id;
        fd_to_client_[raw_fd] = id;
        clients_[id] = std::move(session);
    }
}

void PrismDaemon::HandleClientEvent(ClientId id, std::uint32_t events)
{
    const auto it = clients_.find(id);
    if (it == clients_.end()) {
        return;
    }

    ClientSession &session = *it->second;
    if ((events & EPOLLOUT) != 0 && !session.conn->FlushWrites()) {
        RemoveClient(id);
        return;
    }

    if ((events & (EPOLLIN | EPOLLHUP | EPOLLERR | EPOLLRDHUP)) != 0) {
        std::vector<Frame> frames;
        const bool ok = session.conn->ReadAvailable(frames);
        for (const auto &frame : frames) {
            DispatchFrame(session, frame);
            if (frame.attached_fd >= 0) {
                ::close(frame.attached_fd);
            }
        }

        if (!ok || (events & (EPOLLHUP | EPOLLERR)) != 0) {
            RemoveClient(id);
            return;
        }
    }

    if (clients_.contains(id)) {
        UpdateClientEpoll(session);
    }
}

void PrismDaemon::UpdateClientEpoll(ClientSession &session)
{
    const std::uint32_t mask =
        EPOLLIN | EPOLLRDHUP | (session.conn->HasPendingWrite() ? EPOLLOUT : 0u);
    ModEpollFd(epoll_fd_.Get(), session.conn->Fd(), mask);
}

void PrismDaemon::RemoveClient(ClientId id)
{
    const auto it = clients_.find(id);
    if (it == clients_.end()) {
        return;
    }

    const int raw_fd = it->second->conn->Fd();
    DelEpollFd(epoll_fd_.Get(), raw_fd);
    fd_to_client_.erase(raw_fd);

    UnregisterDynamicServicesForClient(id);

    std::vector<IServiceModule *> live_modules;
    live_modules.reserve(modules_.size());
    for (auto &[svc_id, module] : modules_) {
        (void)svc_id;
        live_modules.push_back(module.get());
    }
    for (IServiceModule *module : live_modules) {
        if (module) {
            module->OnClientDisconnected(id);
        }
    }

    clients_.erase(it);
}

void PrismDaemon::DispatchFrame(ClientSession &session, const Frame &frame)
{
    static constexpr std::array<std::pair<MsgType, FrameHandler>, 6> kFrameHandlers = {{
        {MsgType::Call, &PrismDaemon::HandleCallFrame},
        {MsgType::Reply, &PrismDaemon::HandleReplyFrame},
        {MsgType::Cancel, &PrismDaemon::HandleCancelFrame},
        {MsgType::Subscribe, &PrismDaemon::HandleSubscribeFrame},
        {MsgType::Unsubscribe, &PrismDaemon::HandleUnsubscribeFrame},
        {MsgType::Event, &PrismDaemon::HandleEventFrame},
    }};

    const auto type = static_cast<MsgType>(frame.header.msg_type);
    for (const auto &[key, handler] : kFrameHandlers) {
        if (key == type) {
            (this->*handler)(session, frame);
            return;
        }
    }
}

void PrismDaemon::HandleCallFrame(ClientSession &session, const Frame &frame)
{
    const auto service_id = static_cast<ServiceId>(frame.header.service_id);
    const std::uint32_t method_id = frame.header.method_id;

    if (HasFlag(frame.header.flags, FrameFlags::ProxyEnvelope) ||
        HasFlag(frame.header.flags, FrameFlags::PeerDisconnected)) {
        const proto::ErrorDetail err{"Reserved proxy frame flags are not permitted"};
        Reply(session.id, frame.header.req_id, service_id, method_id, Status::InvalidArgument,
              proto::EncodeDto(err), static_cast<std::uint8_t>(FrameFlags::JsonDto), -1);
        return;
    }

    const AccessDecision decision = policy_.EvaluateCall(session.peer, service_id, method_id);
    if (decision.status != Status::Ok) {
        const proto::ErrorDetail err{decision.detail};
        Reply(session.id, frame.header.req_id, service_id, method_id, decision.status,
              proto::EncodeDto(err), static_cast<std::uint8_t>(FrameFlags::JsonDto), -1);
        return;
    }

    const auto mod_it = modules_.find(frame.header.service_id);
    if (mod_it == modules_.end()) {
        const proto::ErrorDetail err{"Service module not registered"};
        Reply(session.id, frame.header.req_id, service_id, method_id, Status::NotFound,
              proto::EncodeDto(err), static_cast<std::uint8_t>(FrameFlags::JsonDto), -1);
        return;
    }

    const ServiceCallContext ctx{session.id,    frame.header.req_id, service_id,
                                 method_id,     frame.header.flags,  &session.peer,
                                 frame.payload, frame.attached_fd,   this};
    mod_it->second->HandleCall(ctx);
}

void PrismDaemon::HandleCancelFrame(ClientSession &session, const Frame &frame)
{
    for (auto &[svc_id, module] : modules_) {
        (void)svc_id;
        module->HandleCancel(session.id, frame.header.req_id);
    }

    const proto::ErrorDetail err{"Request cancelled"};
    Reply(session.id, frame.header.req_id, static_cast<ServiceId>(frame.header.service_id),
          frame.header.method_id, Status::Cancelled, proto::EncodeDto(err),
          static_cast<std::uint8_t>(FrameFlags::JsonDto), -1);
}

void PrismDaemon::HandleSubscribeFrame(ClientSession &session, const Frame &frame)
{
    const auto service_id = static_cast<ServiceId>(frame.header.service_id);
    const std::uint32_t topic_id = frame.header.method_id;

    if (HasFlag(frame.header.flags, FrameFlags::ProxyEnvelope) ||
        HasFlag(frame.header.flags, FrameFlags::PeerDisconnected)) {
        const proto::ErrorDetail err{"Reserved proxy frame flags are not permitted"};
        Reply(session.id, frame.header.req_id, service_id, topic_id, Status::InvalidArgument,
              proto::EncodeDto(err), static_cast<std::uint8_t>(FrameFlags::JsonDto), -1);
        return;
    }

    const AccessDecision decision = policy_.EvaluateSubscribe(session.peer, service_id, topic_id);
    if (decision.status != Status::Ok) {
        const proto::ErrorDetail err{decision.detail};
        Reply(session.id, frame.header.req_id, service_id, topic_id, decision.status,
              proto::EncodeDto(err), static_cast<std::uint8_t>(FrameFlags::JsonDto), -1);
        return;
    }

    const auto mod_it = modules_.find(frame.header.service_id);
    if (mod_it == modules_.end()) {
        const proto::ErrorDetail err{"Service module not registered"};
        Reply(session.id, frame.header.req_id, service_id, topic_id, Status::NotFound,
              proto::EncodeDto(err), static_cast<std::uint8_t>(FrameFlags::JsonDto), -1);
        return;
    }

    bool defer_reply = false;
    const ServiceSubscribeContext ctx{session.id,    frame.header.req_id, service_id, topic_id,
                                      &session.peer, frame.payload,       this,       &defer_reply};
    const Status status = mod_it->second->HandleSubscribe(ctx);
    if (status == Status::Ok) {
        session.subscriptions[frame.header.req_id] = service_id;
        if (!defer_reply) {
            Reply(session.id, frame.header.req_id, service_id, topic_id, Status::Ok, {},
                  static_cast<std::uint8_t>(FrameFlags::JsonDto), -1);
        }
        return;
    }

    const proto::ErrorDetail err{"Subscription rejected"};
    Reply(session.id, frame.header.req_id, service_id, topic_id, status, proto::EncodeDto(err),
          static_cast<std::uint8_t>(FrameFlags::JsonDto), -1);
}

void PrismDaemon::HandleUnsubscribeFrame(ClientSession &session, const Frame &frame)
{
    const auto sub_it = session.subscriptions.find(frame.header.req_id);
    if (sub_it == session.subscriptions.end()) {
        return;
    }

    const auto mod_it = modules_.find(static_cast<std::uint32_t>(sub_it->second));
    if (mod_it != modules_.end()) {
        mod_it->second->HandleUnsubscribe(session.id, frame.header.req_id);
    }

    session.subscriptions.erase(sub_it);
}

void PrismDaemon::BindAuthoritativeWorker(ClientSession &session)
{
    if (session.peer.uid != ::getuid() || session.proc_start_ticks == 0U) {
        return;
    }

    const auto *record = worker_registry_.LookupLive(session.peer.pid, session.proc_start_ticks);
    if (!record) {
        return;
    }

    session.peer.app_id = record->app_id;
    session.peer.capabilities = record->capabilities;
    session.peer.privileged = record->privileged;
    session.authoritative = true;
    session.context_locked = true;
}

bool PrismDaemon::ApplyClientContext(ClientId id, const proto::broker::RegisterContext &req,
                                     PeerIdentity &out_peer)
{
    const auto it = clients_.find(id);
    if (it == clients_.end()) {
        return false;
    }

    auto &session = *it->second;
    if (!session.authoritative) {
        BindAuthoritativeWorker(session);
    }

    if (session.authoritative) {
        // Authoritative PID binding from prism-launcher is immutable: reject app_id spoofing
        // and ignore any self-asserted capabilities or privilege escalation flags.
        if (req.app_id != session.peer.app_id) {
            policy_.RecordAudit(
                session.peer, proto::broker::kServiceId,
                static_cast<std::uint32_t>(proto::broker::Method::RegisterClientContext),
                Status::PermissionDenied,
                "Blocked app_id spoofing attempt: claimed '" + req.app_id + "'");
            return false;
        }
        out_peer = session.peer;
        return true;
    }

    if (session.context_locked) {
        return false;
    }

    if (config_.strict_authority_mode && session.trust_tier != PeerTrustTier::TrustedAuthority &&
        session.trust_tier != PeerTrustTier::TrustedDevClient) {
        policy_.RecordAudit(
            session.peer, proto::broker::kServiceId,
            static_cast<std::uint32_t>(proto::broker::Method::RegisterClientContext),
            Status::PermissionDenied,
            "Rejected unregistered self-asserted context for '" + req.app_id + "'");
        return false;
    }

    std::vector<std::string> sanitized_caps = req.capabilities;
    std::erase(sanitized_caps, std::string(PRISM_SVC_CAP_FS_GRANT_MINT));
    std::erase(sanitized_caps, std::string(PRISM_SVC_CAP_SERVICE_REGISTER_SYSTEM));
    std::erase(sanitized_caps, std::string(PRISM_SVC_CAP_SHORTCUTS_COMPOSITOR));
    if (session.trust_tier == PeerTrustTier::TrustedAuthority) {
        sanitized_caps.emplace_back(PRISM_SVC_CAP_SERVICE_REGISTER_SYSTEM);
    }

    session.peer.app_id = req.app_id;
    session.peer.capabilities = std::move(sanitized_caps);
    session.peer.privileged = req.privileged && (session.peer.uid == ::getuid());
    session.context_locked = true;
    out_peer = session.peer;
    return true;
}

Status PrismDaemon::RegisterWorkerIdentity(ClientId id, const proto::broker::RegisterWorker &req)
{
    const auto it = clients_.find(id);
    if (it == clients_.end()) {
        return Status::PermissionDenied;
    }

    const auto &session = *it->second;
    if (config_.strict_authority_mode && session.trust_tier != PeerTrustTier::TrustedAuthority) {
        policy_.RecordAudit(
            session.peer, proto::broker::kServiceId,
            static_cast<std::uint32_t>(proto::broker::Method::RegisterWorkerIdentity),
            Status::PermissionDenied,
            "Only trusted launcher authority may register worker identities");
        return Status::PermissionDenied;
    }

    proto::broker::RegisterWorker sanitized = req;
    std::erase(sanitized.capabilities, std::string(PRISM_SVC_CAP_FS_GRANT_MINT));
    std::erase(sanitized.capabilities, std::string(PRISM_SVC_CAP_SERVICE_REGISTER_SYSTEM));
    if (!worker_registry_.Register(sanitized)) {
        return Status::InvalidArgument;
    }

    for (auto &[client_id, client] : clients_) {
        (void)client_id;
        if (client && client->peer.pid == req.worker_pid && !client->authoritative) {
            BindAuthoritativeWorker(*client);
        }
    }
    return Status::Ok;
}

Status PrismDaemon::RevokeWorkerIdentity(ClientId id, const proto::broker::RevokeWorker &req,
                                         bool &out_revoked)
{
    out_revoked = false;
    const auto it = clients_.find(id);
    if (it == clients_.end()) {
        return Status::PermissionDenied;
    }

    const auto &session = *it->second;
    if (config_.strict_authority_mode && session.trust_tier != PeerTrustTier::TrustedAuthority) {
        policy_.RecordAudit(session.peer, proto::broker::kServiceId,
                            static_cast<std::uint32_t>(proto::broker::Method::RevokeWorkerIdentity),
                            Status::PermissionDenied,
                            "Only trusted launcher authority may revoke worker identities");
        return Status::PermissionDenied;
    }

    out_revoked = worker_registry_.Revoke(req.worker_pid);
    session_grants_->RevokePid(req.worker_pid);

    std::vector<ClientId> to_disconnect;
    for (const auto &[client_id, client] : clients_) {
        if (client && client->peer.pid == req.worker_pid && client_id != id) {
            to_disconnect.push_back(client_id);
        }
    }
    for (const ClientId stale_id : to_disconnect) {
        RemoveClient(stale_id);
    }
    return Status::Ok;
}

} // namespace prism::svc
