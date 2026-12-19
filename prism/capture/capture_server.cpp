#include "capture_server_p.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <utility>

namespace prism::capture {

namespace {

constexpr std::size_t kMaxRequestBytes = 16U * 1024U;
constexpr std::size_t kMaxResponseBytes = 10U * 1024U * 1024U;
constexpr std::uint64_t kClientDeadlineNs = 3500000000ULL; // 3.5s hard wall cap
constexpr std::uint32_t kDefaultInlineMaxWidth = 1280U;

static std::uint64_t MonotonicNs() noexcept
{
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(CaptureClock::now().time_since_epoch())
            .count());
}

static bool VerifySameUidPeer(int fd) noexcept
{
    struct ucred cred{};
    socklen_t len = sizeof(cred);
    if (::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) != 0) {
        return false;
    }

    return cred.uid == ::getuid();
}

static CaptureReplyDto MakeErrorReply(std::string message)
{
    CaptureReplyDto reply;
    reply.ok = false;
    reply.error = std::move(message);
    reply.jpeg_available = IsJpegEncoderAvailable();
    return reply;
}

static std::string SerializeReplyBounded(const CaptureReplyDto &reply)
{
    std::string encoded = nlohmann::json(reply).dump();
    if (encoded.size() + 1U > kMaxResponseBytes) {
        const auto fallback = MakeErrorReply("Capture reply exceeded 10 MiB wire safety cap");
        encoded = nlohmann::json(fallback).dump();
    }

    encoded.push_back('\n');
    return encoded;
}

} // namespace

void CaptureServer::ClientSlot::Close() noexcept
{
    if (fd >= 0) {
        ::close(fd);
        fd = -1;
    }

    token = 0;
    phase = ClientPhase::Reading;
    read_buf.clear();
    write_buf.clear();
    write_offset = 0;
    deadline_ns = 0;
}

CaptureServer::CaptureServer(std::filesystem::path socket_path, PipelineConfig pipeline_config)
    : socket_path_(std::move(socket_path)), pipeline_config_(pipeline_config),
      pipeline_(std::move(pipeline_config))
{
}

CaptureServer::~CaptureServer()
{
    Stop();
}

bool CaptureServer::Start(std::string *diagnostic)
{
    Stop();

    if (socket_path_.empty()) {
        socket_path_ = ResolveCaptureSocketPath();
    }

    std::error_code ec;
    if (socket_path_.has_parent_path()) {
        std::filesystem::create_directories(socket_path_.parent_path(), ec);
        if (ec) {
            if (diagnostic) {
                *diagnostic = "Failed to create capture socket directory: " +
                              socket_path_.parent_path().string();
            }
            return false;
        }
        ::chmod(socket_path_.parent_path().c_str(), 0700);
    }

    const std::string sock_str = socket_path_.string();
    struct sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (sock_str.size() >= sizeof(addr.sun_path)) {
        if (diagnostic) {
            *diagnostic = "Capture socket path exceeds UNIX_PATH_MAX";
        }
        return false;
    }
    std::memcpy(addr.sun_path, sock_str.c_str(), sock_str.size() + 1U);

    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        if (diagnostic) {
            *diagnostic = "socket() failed: " + std::string(std::strerror(errno));
        }
        return false;
    }

    ::unlink(sock_str.c_str());
    if (::bind(fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) < 0) {
        const std::string err = std::strerror(errno);
        ::close(fd);
        if (diagnostic) {
            *diagnostic = "bind() failed on '" + sock_str + "': " + err;
        }
        return false;
    }

    ::chmod(sock_str.c_str(), 0600);
    if (::listen(fd, 16) < 0) {
        const std::string err = std::strerror(errno);
        ::close(fd);
        ::unlink(sock_str.c_str());
        if (diagnostic) {
            *diagnostic = "listen() failed: " + err;
        }
        return false;
    }

    if (!pipeline_.Start()) {
        ::close(fd);
        ::unlink(sock_str.c_str());
        if (diagnostic) {
            *diagnostic = "Failed to start capture pipeline";
        }
        return false;
    }

    listen_fd_ = fd;
    return true;
}

void CaptureServer::Stop() noexcept
{
    for (auto &slot : clients_) {
        slot.Close();
    }

    pipeline_.Stop();

    if (listen_fd_ >= 0) {
        ::close(listen_fd_);
        listen_fd_ = -1;
    }

    if (!socket_path_.empty()) {
        ::unlink(socket_path_.c_str());
    }
}

CaptureServer::ClientSlot *CaptureServer::FindFreeSlot() noexcept
{
    for (auto &slot : clients_) {
        if (!slot.Active()) {
            return &slot;
        }
    }

    return nullptr;
}

CaptureServer::ClientSlot *CaptureServer::FindByToken(std::uint64_t token) noexcept
{
    for (auto &slot : clients_) {
        if (slot.Active() && slot.token == token) {
            return &slot;
        }
    }

    return nullptr;
}

void CaptureServer::AcceptPending(std::uint64_t now_ns)
{
    for (std::size_t i = 0; i < kMaxClients; ++i) {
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
        slot->token = next_token_++;
        slot->phase = ClientPhase::Reading;
        slot->read_buf.clear();
        slot->write_buf.clear();
        slot->write_offset = 0;
        slot->deadline_ns = now_ns + kClientDeadlineNs;
    }
}

void CaptureServer::BeginWriteReply(ClientSlot &slot, const CaptureReplyDto &reply)
{
    slot.write_buf = SerializeReplyBounded(reply);
    slot.write_offset = 0;
    slot.phase = ClientPhase::Writing;
    ProcessWrite(slot);
}

void CaptureServer::ProcessRead(ClientSlot &slot)
{
    char buf[2048];
    while (slot.Active() && slot.phase == ClientPhase::Reading) {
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
            BeginWriteReply(slot, MakeErrorReply("Capture request exceeded 16 KiB limit"));
            return;
        }

        slot.read_buf.append(buf, static_cast<std::size_t>(n));
        if (const std::size_t nl = slot.read_buf.find('\n'); nl != std::string::npos) {
            slot.read_buf.resize(nl);
            break;
        }
    }

    const std::string line = std::move(slot.read_buf);
    slot.read_buf.clear();
    DispatchRequestLine(slot, line);
}

void CaptureServer::DispatchRequestLine(ClientSlot &slot, std::string_view raw_line)
{
    const auto parsed = nlohmann::json::parse(raw_line, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
        BeginWriteReply(slot, MakeErrorReply("Malformed capture request JSON"));
        return;
    }

    CaptureRequestDto req;
    try {
        req = parsed.get<CaptureRequestDto>();
    } catch (const std::exception &error) {
        BeginWriteReply(slot, MakeErrorReply(error.what()));
        return;
    }

    const auto op = ParseCaptureOp(req.op);
    if (!op) {
        BeginWriteReply(slot, MakeErrorReply("Unsupported capture op '" + req.op + "'"));
        return;
    }

    if (*op == CaptureOp::Status) {
        const PipelineStats stats = pipeline_.Stats();
        CaptureReplyDto reply;
        reply.ok = true;
        reply.jpeg_available = stats.jpeg_available;
        reply.retained_limit = stats.retained_limit;
        reply.active_workers = stats.active_workers;
        reply.total_captures = stats.total_captures;
        reply.coalesced_hits = stats.coalesced_hits;
        reply.format = std::string(CaptureFormatName(pipeline_config_.default_file_format));
        BeginWriteReply(slot, reply);
        return;
    }

    const auto delivery = ParseCaptureDelivery(req.delivery);
    if (!delivery) {
        BeginWriteReply(slot, MakeErrorReply("Unsupported delivery '" + req.delivery + "'"));
        return;
    }

    const auto format = ParseCaptureFormat(req.format);
    if (!format) {
        BeginWriteReply(slot, MakeErrorReply("Unsupported format '" + req.format + "'"));
        return;
    }

    const CaptureFormat effective_format =
        ResolveEffectiveFormat(*format, *delivery, pipeline_config_.default_file_format);
    if (effective_format == CaptureFormat::Jpeg && !IsJpegEncoderAvailable()) {
        BeginWriteReply(
            slot, MakeErrorReply("JPEG format requested, but prism-captured lacks libturbojpeg"));
        return;
    }

    if (req.max_width == 0U &&
        (*delivery == CaptureDelivery::Inline || *delivery == CaptureDelivery::Both)) {
        req.max_width = kDefaultInlineMaxWidth;
    }

    PendingCaptureJob job;
    job.client_token = slot.token;
    job.request = std::move(req);
    job.delivery = *delivery;
    job.effective_format = effective_format;
    job.submitted_at = CaptureClock::now();

    std::string diag;
    slot.phase = ClientPhase::PendingEncode;
    if (!pipeline_.Submit(std::move(job), &diag)) {
        BeginWriteReply(slot, MakeErrorReply(std::move(diag)));
    }
}

void CaptureServer::ProcessWrite(ClientSlot &slot) noexcept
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

void CaptureServer::DrainCompletions()
{
    const auto completed = pipeline_.DrainCompletions();
    for (const auto &item : completed) {
        ClientSlot *slot = FindByToken(item.client_token);
        if (!slot || slot->phase != ClientPhase::PendingEncode) {
            continue;
        }
        BeginWriteReply(*slot, item.reply);
    }
}

int CaptureServer::Run(const std::atomic<bool> &stop_flag)
{
    std::vector<pollfd> fds;
    std::vector<std::size_t> poll_slot_indices;
    fds.reserve(kMaxClients + 2U);
    poll_slot_indices.reserve(kMaxClients);

    while (!stop_flag.load(std::memory_order_acquire)) {
        fds.clear();
        poll_slot_indices.clear();
        fds.push_back({listen_fd_, POLLIN, 0});
        fds.push_back({pipeline_.CompletionEventFd(), POLLIN, 0});

        const std::uint64_t now_ns = MonotonicNs();
        int timeout_ms = 500;

        for (std::size_t i = 0; i < clients_.size(); ++i) {
            const auto &slot = clients_[i];
            if (!slot.Active()) {
                continue;
            }

            if (now_ns >= slot.deadline_ns) {
                timeout_ms = 0;
            } else {
                const std::uint64_t rem = ((slot.deadline_ns - now_ns) + 999999ULL) / 1000000ULL;
                timeout_ms =
                    std::min(timeout_ms, static_cast<int>(std::min<std::uint64_t>(rem, 500ULL)));
            }

            if (slot.phase == ClientPhase::Reading) {
                fds.push_back({slot.fd, POLLIN, 0});
                poll_slot_indices.push_back(i);
            } else if (slot.phase == ClientPhase::Writing) {
                fds.push_back({slot.fd, POLLOUT, 0});
                poll_slot_indices.push_back(i);
            }
        }

        const int rc = ::poll(fds.data(), fds.size(), timeout_ms);
        if (rc < 0) {
            if (errno == EINTR) {
                continue;
            }
            return 1;
        }

        const std::uint64_t after_ns = MonotonicNs();

        for (std::size_t idx = 0; idx < poll_slot_indices.size(); ++idx) {
            ClientSlot &slot = clients_[poll_slot_indices[idx]];
            if (!slot.Active()) {
                continue;
            }

            const short revents = fds[idx + 2U].revents;
            if ((revents & (POLLERR | POLLNVAL)) != 0 || after_ns >= slot.deadline_ns) {
                slot.Close();
                continue;
            }

            if (slot.phase == ClientPhase::Reading && (revents & (POLLIN | POLLHUP)) != 0) {
                ProcessRead(slot);
            } else if (slot.phase == ClientPhase::Writing && (revents & POLLOUT) != 0) {
                ProcessWrite(slot);
            }
        }

        if ((fds[1].revents & POLLIN) != 0) {
            DrainCompletions();
        }

        for (auto &slot : clients_) {
            if (slot.Active() && after_ns >= slot.deadline_ns) {
                slot.Close();
            }
        }

        if ((fds[0].revents & POLLIN) != 0) {
            AcceptPending(after_ns);
            for (auto &slot : clients_) {
                if (slot.Active() && slot.phase == ClientPhase::Reading && slot.read_buf.empty()) {
                    ProcessRead(slot);
                }
            }
        }
    }

    return 0;
}

} // namespace prism::capture
