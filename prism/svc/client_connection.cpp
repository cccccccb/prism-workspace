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

void ServiceClientConnection::SetProviderHandlers(FrameCallback on_call, FrameCallback on_cancel,
                                                  FrameCallback on_subscribe,
                                                  FrameCallback on_unsubscribe)
{
    on_call_ = std::move(on_call);
    on_cancel_ = std::move(on_cancel);
    on_subscribe_ = std::move(on_subscribe);
    on_unsubscribe_ = std::move(on_unsubscribe);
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

bool ServiceClientConnection::SendReply(std::uint64_t req_id, ServiceId service,
                                        std::uint32_t method_id, Status status,
                                        std::span<const std::uint8_t> payload, std::uint8_t flags,
                                        int attached_fd)
{
    if (!Connected() || req_id == 0U) {
        return false;
    }

    Frame frame;
    frame.header.msg_type = static_cast<std::uint8_t>(MsgType::Reply);
    frame.header.flags = flags;
    frame.header.req_id = req_id;
    frame.header.service_id = static_cast<std::uint32_t>(service);
    frame.header.method_id = method_id;
    frame.header.status_code = static_cast<std::uint32_t>(status);
    frame.payload.assign(payload.begin(), payload.end());
    frame.attached_fd = attached_fd;

    if (!conn_->QueueFrame(frame)) {
        return false;
    }

    conn_->FlushWrites();
    return true;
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

bool ServiceClientConnection::SendEvent(std::uint64_t sub_id, ServiceId service,
                                        std::uint32_t topic_id,
                                        std::span<const std::uint8_t> payload, std::uint8_t flags,
                                        int attached_fd)
{
    if (!Connected()) {
        return false;
    }

    Frame frame;
    frame.header.msg_type = static_cast<std::uint8_t>(MsgType::Event);
    frame.header.flags = flags;
    frame.header.req_id = sub_id;
    frame.header.service_id = static_cast<std::uint32_t>(service);
    frame.header.method_id = topic_id;
    frame.header.status_code = static_cast<std::uint32_t>(Status::Ok);
    frame.payload.assign(payload.begin(), payload.end());
    frame.attached_fd = attached_fd;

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
    switch (static_cast<MsgType>(frame.header.msg_type)) {
    case MsgType::Reply:
        if (on_reply_) {
            on_reply_(frame);
        }
        break;
    case MsgType::Event:
        if (on_event_) {
            on_event_(frame);
        }
        break;
    case MsgType::Call:
        if (on_call_) {
            on_call_(frame);
        }
        break;
    case MsgType::Cancel:
        if (on_cancel_) {
            on_cancel_(frame);
        }
        break;
    case MsgType::Subscribe:
        if (on_subscribe_) {
            on_subscribe_(frame);
        }
        break;
    case MsgType::Unsubscribe:
        if (on_unsubscribe_) {
            on_unsubscribe_(frame);
        }
        break;
    }
}

} // namespace prism::svc
