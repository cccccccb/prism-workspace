#include "prism/svc/transport.hpp"

#include <array>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace prism::svc {

namespace {

static void CloseFdIfValid(int &fd) noexcept
{
    if (fd >= 0) {
        ::close(fd);
        fd = -1;
    }
}

static bool ExtractAncillaryFd(msghdr &msg, ScopedFd &target) noexcept
{
    for (cmsghdr *cmsg = CMSG_FIRSTHDR(&msg); cmsg != nullptr; cmsg = CMSG_NXTHDR(&msg, cmsg)) {
        if (cmsg->cmsg_level != SOL_SOCKET || cmsg->cmsg_type != SCM_RIGHTS) {
            continue;
        }

        const std::size_t payload_bytes = cmsg->cmsg_len - CMSG_LEN(0);
        const std::size_t fd_count = payload_bytes / sizeof(int);
        const auto *fds = reinterpret_cast<const int *>(CMSG_DATA(cmsg));

        for (std::size_t i = 0; i < fd_count; ++i) {
            if (!target) {
                target.Reset(fds[i]);
            } else {
                ::close(fds[i]);
            }
        }
    }
    return static_cast<bool>(target);
}

} // namespace

ScopedFd::~ScopedFd() noexcept
{
    CloseFdIfValid(fd_);
}

ScopedFd::ScopedFd(ScopedFd &&other) noexcept : fd_(other.Release())
{
}

ScopedFd &ScopedFd::operator=(ScopedFd &&other) noexcept
{
    if (this != &other) {
        CloseFdIfValid(fd_);
        fd_ = other.Release();
    }
    return *this;
}

int ScopedFd::Release() noexcept
{
    const int current = fd_;
    fd_ = -1;
    return current;
}

void ScopedFd::Reset(int fd) noexcept
{
    if (fd_ != fd) {
        CloseFdIfValid(fd_);
        fd_ = fd;
    }
}

ScopedFd ScopedFd::Duplicate(int fd) noexcept
{
    if (fd < 0) {
        return {};
    }
    const int dup_fd = ::fcntl(fd, F_DUPFD_CLOEXEC, 0);
    return ScopedFd(dup_fd);
}

std::filesystem::path ResolveDefaultSocketPath()
{
    if (const char *env_path = std::getenv(PRISM_SVC_ENV_SOCKET); env_path && env_path[0] != '\0') {
        return std::filesystem::path(env_path);
    }

    if (const char *xdg = std::getenv("XDG_RUNTIME_DIR"); xdg && xdg[0] != '\0') {
        return std::filesystem::path(xdg) / PRISM_SVC_DEFAULT_SOCKET_NAME;
    }

    return std::filesystem::path("/tmp") /
           (std::string("prismd-") + std::to_string(::getuid()) + ".sock");
}

bool SetNonBlockingCloexec(int fd) noexcept
{
    if (fd < 0) {
        return false;
    }

    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags < 0 || ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        return false;
    }

    const int fd_flags = ::fcntl(fd, F_GETFD, 0);
    if (fd_flags < 0 || ::fcntl(fd, F_SETFD, fd_flags | FD_CLOEXEC) < 0) {
        return false;
    }

    return true;
}

bool QueryPeerCredentials(int fd, std::uint32_t &pid, std::uint32_t &uid,
                          std::uint32_t &gid) noexcept
{
    if (fd < 0) {
        return false;
    }

    ucred cred{};
    socklen_t len = sizeof(cred);
    if (::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) != 0) {
        return false;
    }

    pid = static_cast<std::uint32_t>(cred.pid);
    uid = static_cast<std::uint32_t>(cred.uid);
    gid = static_cast<std::uint32_t>(cred.gid);
    return true;
}

UdsConnection::UdsConnection(ScopedFd fd) : fd_(std::move(fd))
{
    incoming_header_.reserve(32);
}

UdsConnection::~UdsConnection() = default;

bool UdsConnection::QueueFrame(const Frame &frame)
{
    if (closed_ || !fd_ || frame.payload.size() > PRISM_SVC_MAX_PAYLOAD_BYTES) {
        return false;
    }

    FrameHeader header = frame.header;
    header.magic = PRISM_SVC_WIRE_MAGIC;
    header.version = PRISM_SVC_WIRE_VERSION;
    header.payload_len = static_cast<std::uint32_t>(frame.payload.size());
    if (frame.attached_fd >= 0) {
        header.flags |= static_cast<std::uint8_t>(FrameFlags::HasFds);
    }

    OutgoingPacket packet;
    packet.bytes.resize(32 + frame.payload.size());
    EncodeFrameHeader(header, std::span<std::uint8_t, 32>(packet.bytes.data(), 32));
    if (!frame.payload.empty()) {
        std::memcpy(packet.bytes.data() + 32, frame.payload.data(), frame.payload.size());
    }

    if (frame.attached_fd >= 0) {
        packet.fd = ScopedFd::Duplicate(frame.attached_fd);
        if (!packet.fd) {
            return false;
        }
    }

    outgoing_.push_back(std::move(packet));
    return true;
}

bool UdsConnection::FlushWrites()
{
    if (closed_ || !fd_) {
        return false;
    }

    while (!outgoing_.empty()) {
        auto &front = outgoing_.front();
        iovec iov{};
        iov.iov_base = front.bytes.data() + front.sent;
        iov.iov_len = front.bytes.size() - front.sent;

        msghdr msg{};
        msg.msg_iov = &iov;
        msg.msg_iovlen = 1;

        alignas(cmsghdr) std::array<char, CMSG_SPACE(sizeof(int))> cmsg_buf{};
        const bool attach_fd = front.sent == 0 && static_cast<bool>(front.fd);
        if (attach_fd) {
            msg.msg_control = cmsg_buf.data();
            msg.msg_controllen = cmsg_buf.size();
            cmsghdr *cmsg = CMSG_FIRSTHDR(&msg);
            cmsg->cmsg_level = SOL_SOCKET;
            cmsg->cmsg_type = SCM_RIGHTS;
            cmsg->cmsg_len = CMSG_LEN(sizeof(int));
            const int raw_fd = front.fd.Get();
            std::memcpy(CMSG_DATA(cmsg), &raw_fd, sizeof(int));
        }

        const ssize_t n = ::sendmsg(fd_.Get(), &msg, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }

            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return true;
            }

            closed_ = true;
            return false;
        }

        if (n == 0) {
            closed_ = true;
            return false;
        }

        front.sent += static_cast<std::size_t>(n);
        if (attach_fd) {
            front.fd.Reset();
        }

        if (front.sent == front.bytes.size()) {
            outgoing_.pop_front();
        }
    }

    return true;
}

bool UdsConnection::ReadAvailable(std::vector<Frame> &out_frames)
{
    if (closed_ || !fd_) {
        return false;
    }

    while (true) {
        std::size_t want = 0;
        std::uint8_t *dst = nullptr;

        if (!header_ready_) {
            const std::size_t cur = incoming_header_.size();
            want = 32 - cur;
            incoming_header_.resize(32);
            dst = incoming_header_.data() + cur;
        } else {
            const std::size_t cur = incoming_payload_.size();
            want = current_header_.payload_len - cur;
            if (want == 0) {
                Frame ready;
                ready.header = current_header_;
                ready.payload = std::move(incoming_payload_);
                ready.attached_fd = incoming_fd_.Release();
                out_frames.push_back(std::move(ready));
                ResetIncoming();
                continue;
            }
            incoming_payload_.resize(current_header_.payload_len);
            dst = incoming_payload_.data() + cur;
        }

        iovec iov{};
        iov.iov_base = dst;
        iov.iov_len = want;

        alignas(cmsghdr) std::array<char, CMSG_SPACE(sizeof(int) * 4)> cmsg_buf{};
        msghdr msg{};
        msg.msg_iov = &iov;
        msg.msg_iovlen = 1;
        msg.msg_control = cmsg_buf.data();
        msg.msg_controllen = cmsg_buf.size();

        const ssize_t n = ::recvmsg(fd_.Get(), &msg, MSG_CMSG_CLOEXEC);
        if (n < 0) {
            if (!header_ready_) {
                incoming_header_.resize(32 - want);
            } else {
                incoming_payload_.resize(current_header_.payload_len - want);
            }

            if (errno == EINTR) {
                continue;
            }

            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return true;
            }

            closed_ = true;
            return false;
        }

        if (n == 0) {
            closed_ = true;
            return false;
        }

        ExtractAncillaryFd(msg, incoming_fd_);

        if (!header_ready_) {
            const std::size_t have = (32 - want) + static_cast<std::size_t>(n);
            incoming_header_.resize(have);
            if (have < 32) {
                continue;
            }

            if (!DecodeFrameHeader(std::span<const std::uint8_t, 32>(incoming_header_.data(), 32),
                                   current_header_)) {
                closed_ = true;
                return false;
            }

            header_ready_ = true;
            incoming_payload_.clear();
            incoming_payload_.reserve(current_header_.payload_len);

            if (current_header_.payload_len == 0) {
                Frame ready;
                ready.header = current_header_;
                ready.attached_fd = incoming_fd_.Release();
                out_frames.push_back(std::move(ready));
                ResetIncoming();
            }
        } else {
            const std::size_t have =
                (current_header_.payload_len - want) + static_cast<std::size_t>(n);
            incoming_payload_.resize(have);

            if (have == current_header_.payload_len) {
                Frame ready;
                ready.header = current_header_;
                ready.payload = std::move(incoming_payload_);
                ready.attached_fd = incoming_fd_.Release();
                out_frames.push_back(std::move(ready));
                ResetIncoming();
            }
        }
    }
}

void UdsConnection::ResetIncoming() noexcept
{
    incoming_header_.clear();
    incoming_payload_.clear();
    incoming_fd_.Reset();
    current_header_ = {};
    header_ready_ = false;
}

} // namespace prism::svc
