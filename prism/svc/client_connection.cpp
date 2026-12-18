#include "prism/svc/transport.hpp"

#include <cerrno>
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace prism::svc {

ServiceClientConnection::ServiceClientConnection() = default;

ServiceClientConnection::~ServiceClientConnection() = default;

bool ServiceClientConnection::Connect(const std::filesystem::path &socket_path)
{
    Disconnect();

    const std::filesystem::path resolved =
        socket_path.empty() ? ResolveDefaultSocketPath() : socket_path;
    const std::string path_str = resolved.string();

    sockaddr_un addr{};
    if (path_str.empty() || path_str.size() >= sizeof(addr.sun_path)) {
        return false;
    }

    ScopedFd fd(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));
    if (!fd) {
        return false;
    }

    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, path_str.c_str(), path_str.size() + 1);

    if (::connect(fd.Get(), reinterpret_cast<const sockaddr *>(&addr), sizeof(addr)) != 0) {
        return false;
    }

    if (!SetNonBlockingCloexec(fd.Get())) {
        return false;
    }

    conn_ = std::make_unique<UdsConnection>(std::move(fd));
    return true;
}

void ServiceClientConnection::Disconnect() noexcept
{
    conn_.reset();
}

bool ServiceClientConnection::Connected() const noexcept
{
    return conn_ && !conn_->Closed();
}

int ServiceClientConnection::Fd() const noexcept
{
    return Connected() ? conn_->Fd() : -1;
}

bool ServiceClientConnection::HasPendingWrite() const noexcept
{
    return Connected() && conn_->HasPendingWrite();
}

void ServiceClientConnection::SetHandlers(ReplyCallback on_reply, EventCallback on_event)
{
    on_reply_ = std::move(on_reply);
    on_event_ = std::move(on_event);
}

std::uint64_t ServiceClientConnection::SendCall(ServiceId service, std::uint32_t method_id,
                                                std::span<const std::uint8_t> payload,
                                                std::uint8_t flags, int attached_fd)
{
    if (!Connected()) {
        return 0;
    }

    Frame frame;
    frame.header.msg_type = static_cast<std::uint8_t>(MsgType::Call);
    frame.header.flags = flags;
    frame.header.req_id = next_id_++;
    frame.header.service_id = static_cast<std::uint32_t>(service);
    frame.header.method_id = method_id;
    frame.payload.assign(payload.begin(), payload.end());
    frame.attached_fd = attached_fd;

    if (!conn_->QueueFrame(frame)) {
        return 0;
    }

    conn_->FlushWrites();
    return frame.header.req_id;
}

bool ServiceClientConnection::SendCancel(std::uint64_t req_id)
{
    if (!Connected() || req_id == 0) {
        return false;
    }

    Frame frame;
    frame.header.msg_type = static_cast<std::uint8_t>(MsgType::Cancel);
    frame.header.req_id = req_id;

    if (!conn_->QueueFrame(frame)) {
        return false;
    }

    conn_->FlushWrites();
    return true;
}

std::uint64_t ServiceClientConnection::SendSubscribe(ServiceId service, std::uint32_t topic_id,
                                                     std::span<const std::uint8_t> filter_payload,
                                                     std::uint8_t flags)
{
    if (!Connected()) {
        return 0;
    }

    Frame frame;
    frame.header.msg_type = static_cast<std::uint8_t>(MsgType::Subscribe);
    frame.header.flags = flags;
    frame.header.req_id = next_id_++;
    frame.header.service_id = static_cast<std::uint32_t>(service);
    frame.header.method_id = topic_id;
    frame.payload.assign(filter_payload.begin(), filter_payload.end());

    if (!conn_->QueueFrame(frame)) {
        return 0;
    }

    conn_->FlushWrites();
    return frame.header.req_id;
}

bool ServiceClientConnection::SendUnsubscribe(std::uint64_t sub_id)
{
    if (!Connected() || sub_id == 0) {
        return false;
    }

    Frame frame;
    frame.header.msg_type = static_cast<std::uint8_t>(MsgType::Unsubscribe);
    frame.header.req_id = sub_id;

    if (!conn_->QueueFrame(frame)) {
        return false;
    }

    conn_->FlushWrites();
    return true;
}

bool ServiceClientConnection::Flush()
{
    if (!Connected()) {
        return false;
    }

    if (!conn_->FlushWrites()) {
        Disconnect();
        return false;
    }

    return true;
}

bool ServiceClientConnection::Pump(int timeout_ms)
{
    if (!Connected()) {
        return false;
    }

    pollfd pfd{};
    pfd.fd = conn_->Fd();
    pfd.events = POLLIN | (conn_->HasPendingWrite() ? POLLOUT : 0);

    const int rc = ::poll(&pfd, 1, timeout_ms);
    if (rc < 0) {
        return errno == EINTR;
    }

    if (rc == 0) {
        return true;
    }

    if ((pfd.revents & POLLOUT) != 0 && !conn_->FlushWrites()) {
        Disconnect();
        return false;
    }

    if ((pfd.revents & (POLLIN | POLLHUP | POLLERR)) != 0) {
        std::vector<Frame> frames;
        const bool ok = conn_->ReadAvailable(frames);
        for (const auto &frame : frames) {
            HandleIncomingFrame(frame);
            if (frame.attached_fd >= 0) {
                ::close(frame.attached_fd);
            }
        }

        if (!ok) {
            Disconnect();
            return false;
        }
    }

    return true;
}

void ServiceClientConnection::HandleIncomingFrame(const Frame &frame)
{
    const auto type = static_cast<MsgType>(frame.header.msg_type);
    if (type == MsgType::Reply && on_reply_) {
        on_reply_(frame);
        return;
    }

    if (type == MsgType::Event && on_event_) {
        on_event_(frame);
    }
}

} // namespace prism::svc
