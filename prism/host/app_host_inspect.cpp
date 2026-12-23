#include "app_host_inspect_p.hpp"

#include "prism/lumen/host_inspect.hpp"
#include "prism/sdk/module_session.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace prism::sdk {

namespace {

constexpr std::size_t kMaxRequestBytes = 256U * 1024U;
constexpr std::size_t kMaxResponseBytes = 512U * 1024U;
constexpr std::uint64_t kClientDeadlineNs = 200000000ULL; // 200 ms hard wall cap

static bool VerifySameUidPeer(int fd) noexcept
{
    struct ucred cred{};
    socklen_t len = sizeof(cred);
    if (::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) != 0) {
        return false;
    }

    return cred.uid == ::getuid();
}

static lumen::HostInspectReplyDto MakeErrorReply(std::string_view app_id, std::uint64_t instance_id,
                                                 std::string error)
{
    lumen::HostInspectReplyDto reply;
    reply.ok = false;
    reply.error = std::move(error);
    reply.app_id = std::string(app_id);
    reply.instance_id = instance_id;
    reply.pid = static_cast<std::uint32_t>(::getpid());
    return reply;
}

static std::string SerializeReplyBounded(const lumen::HostInspectReplyDto &reply,
                                         std::string_view app_id, std::uint64_t instance_id)
{
    std::string encoded =
        nlohmann::json(reply).dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    if (encoded.size() + 1U > kMaxResponseBytes) {
        const auto fallback =
            MakeErrorReply(app_id, instance_id, "Inspect snapshot exceeded response size cap");
        encoded =
            nlohmann::json(fallback).dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    }

    encoded.push_back('\n');
    return encoded;
}

} // namespace

void AppHostInspectServer::ClientSlot::Close() noexcept
{
    if (fd >= 0) {
        ::close(fd);
        fd = -1;
    }

    phase = ClientPhase::Reading;
    read_buf.clear();
    write_buf.clear();
    write_offset = 0;
    deadline_ns = 0;
}

AppHostInspectServer::~AppHostInspectServer()
{
    Stop();
}

bool AppHostInspectServer::Start(std::uint64_t instance_id, std::string app_id)
{
    Stop();

    if (instance_id == 0) {
        return false;
    }

    const std::filesystem::path dir = lumen::ResolveHostInspectDir();
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        return false;
    }
    ::chmod(dir.c_str(), 0700);

    const std::filesystem::path path = lumen::HostInspectSocketPath(instance_id);
    const std::string path_str = path.string();

    struct sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (path_str.size() >= sizeof(addr.sun_path)) {
        return false;
    }
    std::memcpy(addr.sun_path, path_str.c_str(), path_str.size() + 1U);

    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return false;
    }

    ::unlink(path_str.c_str());
    if (::bind(fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) < 0) {
        ::close(fd);
        return false;
    }

    ::chmod(path_str.c_str(), 0600);
    if (::listen(fd, 8) < 0) {
        ::close(fd);
        ::unlink(path_str.c_str());
        return false;
    }

    listen_fd_ = fd;
    instance_id_ = instance_id;
    app_id_ = std::move(app_id);
    socket_path_ = path;
    return true;
}

void AppHostInspectServer::Stop() noexcept
{
    for (auto &slot : clients_) {
        slot.Close();
    }

    if (listen_fd_ >= 0) {
        ::close(listen_fd_);
        listen_fd_ = -1;
    }

    if (!socket_path_.empty()) {
        ::unlink(socket_path_.c_str());
        socket_path_.clear();
    }

    instance_id_ = 0;
    app_id_.clear();
}

std::size_t AppHostInspectServer::AppendPollFds(std::vector<pollfd> &fds) const
{
    const std::size_t start = fds.size();
    if (listen_fd_ < 0) {
        return start;
    }

    fds.push_back({listen_fd_, POLLIN, 0});
    for (const auto &slot : clients_) {
        if (!slot.Active()) {
            continue;
        }

        const short events = (slot.phase == ClientPhase::Reading) ? POLLIN : POLLOUT;
        fds.push_back({slot.fd, events, 0});
    }

    return start;
}

int AppHostInspectServer::TimeoutMs(std::uint64_t now_ns, int current_timeout_ms) const noexcept
{
    int result = current_timeout_ms;
    for (const auto &slot : clients_) {
        if (!slot.Active()) {
            continue;
        }

        if (now_ns >= slot.deadline_ns) {
            return 0;
        }

        const std::uint64_t rem_ms = ((slot.deadline_ns - now_ns) + 999999ULL) / 1000000ULL;
        const int clamped = static_cast<int>(std::min<std::uint64_t>(rem_ms, 1000ULL));
        if (result < 0 || clamped < result) {
            result = clamped;
        }
    }

    return result;
}

AppHostInspectServer::ClientSlot *AppHostInspectServer::FindFreeSlot() noexcept
{
    for (auto &slot : clients_) {
        if (!slot.Active()) {
            return &slot;
        }
    }

    return nullptr;
}

void AppHostInspectServer::AcceptPending(std::uint64_t now_ns)
{
    for (std::size_t accepted = 0; accepted < kMaxActiveClients; ++accepted) {
        const int client_fd = ::accept4(listen_fd_, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (client_fd < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }

        if (!VerifySameUidPeer(client_fd)) {
            ::close(client_fd);
            continue;
        }

        ClientSlot *slot = FindFreeSlot();
        if (!slot) {
            ::close(client_fd);
            continue;
        }

        slot->fd = client_fd;
        slot->phase = ClientPhase::Reading;
        slot->read_buf.clear();
        slot->write_buf.clear();
        slot->write_offset = 0;
        slot->deadline_ns = now_ns + kClientDeadlineNs;
    }
}

void AppHostInspectServer::Pump(std::uint64_t now_ns, std::span<const pollfd> poll_fds,
                                std::size_t fd_offset, AppHostLumenController &lumen,
                                ModuleSession *business, bool host_healthy)
{
    if (listen_fd_ < 0) {
        return;
    }

    bool listen_ready = false;
    if (fd_offset < poll_fds.size() && poll_fds[fd_offset].fd == listen_fd_) {
        listen_ready = (poll_fds[fd_offset].revents & POLLIN) != 0;
    }

    std::size_t cursor = fd_offset + 1U;
    for (auto &slot : clients_) {
        if (!slot.Active()) {
            continue;
        }

        short revents = 0;
        if (cursor < poll_fds.size() && poll_fds[cursor].fd == slot.fd) {
            revents = poll_fds[cursor].revents;
            ++cursor;
        }

        if ((revents & (POLLERR | POLLNVAL)) != 0 || now_ns >= slot.deadline_ns) {
            slot.Close();
            continue;
        }

        if (slot.phase == ClientPhase::Reading && (revents & (POLLIN | POLLHUP)) != 0) {
            ProcessRead(slot, lumen, business, host_healthy);
        } else if (slot.phase == ClientPhase::Writing && (revents & POLLOUT) != 0) {
            ProcessWrite(slot);
        }
    }

    if (!listen_ready) {
        return;
    }

    AcceptPending(now_ns);
    for (auto &slot : clients_) {
        if (slot.Active() && slot.phase == ClientPhase::Reading && slot.read_buf.empty()) {
            ProcessRead(slot, lumen, business, host_healthy);
        }
    }
}

void AppHostInspectServer::ProcessRead(ClientSlot &slot, AppHostLumenController &lumen,
                                       ModuleSession *business, bool host_healthy)
{
    char buf[2048];
    while (slot.Active()) {
        const ssize_t n = ::read(slot.fd, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return;
            }
            slot.Close();
            return;
        }

        if (n == 0) {
            if (slot.read_buf.empty()) {
                slot.Close();
                return;
            }
            break;
        }

        if (slot.read_buf.size() + static_cast<std::size_t>(n) > kMaxRequestBytes) {
            const auto err = MakeErrorReply(app_id_, instance_id_, "Inspect request too large");
            slot.write_buf = SerializeReplyBounded(err, app_id_, instance_id_);
            slot.write_offset = 0;
            slot.phase = ClientPhase::Writing;
            ProcessWrite(slot);
            return;
        }

        slot.read_buf.append(buf, static_cast<std::size_t>(n));
        if (const std::size_t nl = slot.read_buf.find('\n'); nl != std::string::npos) {
            slot.read_buf.resize(nl);
            break;
        }
    }

    slot.write_buf = ExecuteRequestLine(slot.read_buf, lumen, business, host_healthy);
    slot.read_buf.clear();
    slot.write_offset = 0;
    slot.phase = ClientPhase::Writing;
    ProcessWrite(slot);
}

void AppHostInspectServer::ProcessWrite(ClientSlot &slot) noexcept
{
    while (slot.Active() && slot.write_offset < slot.write_buf.size()) {
        const ssize_t n = ::send(slot.fd, slot.write_buf.data() + slot.write_offset,
                                 slot.write_buf.size() - slot.write_offset, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return;
            }
            slot.Close();
            return;
        }

        if (n == 0) {
            slot.Close();
            return;
        }

        slot.write_offset += static_cast<std::size_t>(n);
    }

    if (slot.write_offset >= slot.write_buf.size()) {
        slot.Close();
    }
}

std::string AppHostInspectServer::ExecuteRequestLine(std::string_view raw_line,
                                                     AppHostLumenController &lumen,
                                                     ModuleSession *business, bool host_healthy)
{
    if (!host_healthy) {
        return SerializeReplyBounded(
            MakeErrorReply(app_id_, instance_id_, "Host is shutting down or failed"), app_id_,
            instance_id_);
    }

    const auto parsed = nlohmann::json::parse(raw_line, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
        return SerializeReplyBounded(
            MakeErrorReply(app_id_, instance_id_, "Malformed inspect request JSON"), app_id_,
            instance_id_);
    }

    lumen::HostInspectRequestDto req;
    try {
        req = parsed.get<lumen::HostInspectRequestDto>();
    } catch (const std::exception &error) {
        return SerializeReplyBounded(MakeErrorReply(app_id_, instance_id_, error.what()), app_id_,
                                     instance_id_);
    }

    const auto op = lumen::ParseHostInspectOp(req.op);
    if (!op) {
        return SerializeReplyBounded(
            MakeErrorReply(app_id_, instance_id_, "Unsupported host inspect op '" + req.op + "'"),
            app_id_, instance_id_);
    }

    const auto pid = static_cast<std::uint32_t>(::getpid());
    lumen::HostInspectReplyDto reply;

    switch (*op) {
    case lumen::HostInspectOp::Inspect:
        reply = lumen::BuildHostInspectSnapshot(lumen.Session(), app_id_, instance_id_, pid);
        break;
    case lumen::HostInspectOp::InvokeAction: {
        if (!business) {
            reply = MakeErrorReply(app_id_, instance_id_, "No active business module in host");
            break;
        }

        std::vector<lumen::RuntimeValue> values;
        std::string diag;
        if (!lumen::ConvertHostActionArgs(req.args, values, &diag)) {
            reply = MakeErrorReply(app_id_, instance_id_, std::move(diag));
            break;
        }

        const auto event =
            lumen.Session().ResolveNamedAction(req.action_name, std::move(values), &diag);
        if (!event) {
            reply = MakeErrorReply(app_id_, instance_id_, std::move(diag));
            break;
        }

        business->DeliverTypedAction(*event);
        business->PumpServices();
        reply = lumen::BuildHostInspectSnapshot(lumen.Session(), app_id_, instance_id_, pid);
        break;
    }
    case lumen::HostInspectOp::HotReload: {
        const bool has_source = !req.source.empty();
        const bool has_file = !req.file_path.empty();
        if (has_source == has_file) {
            reply = MakeErrorReply(app_id_, instance_id_,
                                   "Hot-reload requires exactly one of 'source' or 'file_path'");
            break;
        }

        std::string diag;
        const bool ok = has_source ? lumen.HotReloadSource(req.source, req.uri, &diag)
                                   : lumen.HotReloadFile(req.file_path, &diag);
        if (!ok) {
            reply = MakeErrorReply(app_id_, instance_id_, std::move(diag));
            break;
        }

        reply = lumen::BuildHostInspectSnapshot(lumen.Session(), app_id_, instance_id_, pid);
        break;
    }
    }

    return SerializeReplyBounded(reply, app_id_, instance_id_);
}

} // namespace prism::sdk
