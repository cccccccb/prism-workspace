#include "capture_server_p.hpp"

#include "prism/mcp/provider_dto.hpp"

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
constexpr std::string_view kToolCaptureScreenshot = "prism_capture_screenshot";
constexpr std::string_view kErrInvalidArgument = "invalid_argument";
constexpr std::string_view kErrScreenshotFailed = "screenshot_failed";
constexpr std::string_view kErrUnknownTool = "unknown_tool";

struct McpScreenshotResultDto {
    std::string output_name;
    std::string delivery;
    std::string format;
    std::string file_path;
    std::uint32_t width{0};
    std::uint32_t height{0};
    std::uint32_t native_width{0};
    std::uint32_t native_height{0};
    std::size_t encoded_bytes{0};
    std::uint64_t capture_ms{0};
    std::uint64_t encode_ms{0};
    std::uint64_t total_ms{0};
    bool coalesced{false};
    bool jpeg_available{false};
    std::string mime_type;
    bool image_included{false};
};

struct McpCaptureOverviewDto {
    bool connected{true};
    bool jpeg_available{false};
    std::size_t active_workers{0};
    std::size_t retained_limit{0};
    std::uint64_t total_captures{0};
    std::uint64_t coalesced_hits{0};
    std::string default_file_format;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(McpScreenshotResultDto, output_name, delivery, format, file_path,
                                   width, height, native_width, native_height, encoded_bytes,
                                   capture_ms, encode_ms, total_ms, coalesced, jpeg_available,
                                   mime_type, image_included)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(McpCaptureOverviewDto, connected, jpeg_available, active_workers,
                                   retained_limit, total_captures, coalesced_hits,
                                   default_file_format)

static mcp::ProviderInvokeReplyDto BuildMcpCaptureReply(const CaptureReplyDto &shot)
{
    if (!shot.ok) {
        return mcp::MakeProviderError(std::string(kErrScreenshotFailed), shot.error);
    }

    const bool attached = (shot.delivery == PRISM_CAPTURE_DELIVERY_INLINE ||
                           shot.delivery == PRISM_CAPTURE_DELIVERY_BOTH) &&
                          !shot.data_base64.empty();
    const McpScreenshotResultDto dto{
        shot.output_name,   shot.delivery,       shot.format,       shot.file_path,
        shot.width,         shot.height,         shot.native_width, shot.native_height,
        shot.encoded_bytes, shot.capture_ms,     shot.encode_ms,    shot.total_ms,
        shot.coalesced,     shot.jpeg_available, shot.mime_type,    attached,
    };

    mcp::TemplateVars vars = {
        {"output_name", dto.output_name},
        {"delivery", dto.delivery},
        {"format", dto.format},
        {"file_path", dto.file_path},
        {"width", std::to_string(dto.width)},
        {"height", std::to_string(dto.height)},
        {"png_bytes", std::to_string(dto.encoded_bytes)},
        {"capture_ms", std::to_string(dto.total_ms)},
    };

    mcp::ProviderInvokeReplyDto reply =
        mcp::MakeProviderOk(nlohmann::json(dto), true, std::move(vars));
    if (attached) {
        reply.attachments.push_back(
            {std::string(mcp::kAttachmentTypeImage), dto.mime_type, shot.data_base64});
    }
    return reply;
}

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

static std::string SerializeJsonBounded(const nlohmann::json &payload, bool mcp_mode)
{
    std::string encoded = payload.dump();
    if (encoded.size() + 1U > kMaxResponseBytes) {
        if (mcp_mode) {
            const auto fallback = mcp::MakeProviderError(
                std::string(kErrScreenshotFailed), "Capture reply exceeded 10 MiB wire safety cap");
            encoded = nlohmann::json(fallback).dump();
        } else {
            const auto fallback = MakeErrorReply("Capture reply exceeded 10 MiB wire safety cap");
            encoded = nlohmann::json(fallback).dump();
        }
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
        slot->mcp_mode = false;
        slot->read_buf.clear();
        slot->write_buf.clear();
        slot->write_offset = 0;
        slot->deadline_ns = now_ns + kClientDeadlineNs;
    }
}

void CaptureServer::BeginWriteReply(ClientSlot &slot, const CaptureReplyDto &reply)
{
    BeginWriteJson(slot, nlohmann::json(reply));
}

void CaptureServer::BeginWriteJson(ClientSlot &slot, const nlohmann::json &payload)
{
    slot.write_buf = SerializeJsonBounded(payload, slot.mcp_mode);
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

    if (*op == CaptureOp::McpInvoke) {
        slot.mcp_mode = true;
        DispatchMcpInvoke(slot, parsed);
        return;
    }

    if (*op == CaptureOp::McpOverview) {
        slot.mcp_mode = true;
        DispatchMcpOverview(slot);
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

void CaptureServer::DispatchMcpInvoke(ClientSlot &slot, const nlohmann::json &parsed)
{
    mcp::ProviderInvokeRequestDto inv;
    try {
        inv = parsed.get<mcp::ProviderInvokeRequestDto>();
    } catch (const std::exception &error) {
        BeginWriteJson(slot, nlohmann::json(mcp::MakeProviderError(std::string(kErrInvalidArgument),
                                                                   error.what())));
        return;
    }

    if (inv.tool != kToolCaptureScreenshot) {
        BeginWriteJson(
            slot, nlohmann::json(mcp::MakeProviderError(std::string(kErrUnknownTool), inv.tool)));
        return;
    }

    const nlohmann::json &args = inv.arguments;
    const std::string delivery_str =
        mcp::GetJsonString(args, "delivery").value_or(PRISM_CAPTURE_DELIVERY_FILE);
    const auto delivery = ParseCaptureDelivery(delivery_str);
    if (!delivery) {
        BeginWriteJson(slot, nlohmann::json(mcp::MakeProviderError(
                                 std::string(kErrInvalidArgument),
                                 "Unsupported delivery '" + delivery_str +
                                     "'; expected 'file', 'inline', or 'both'")));
        return;
    }

    const std::string format_str =
        mcp::GetJsonString(args, "format").value_or(PRISM_CAPTURE_FORMAT_AUTO);
    const auto format = ParseCaptureFormat(format_str);
    if (!format) {
        BeginWriteJson(slot, nlohmann::json(mcp::MakeProviderError(
                                 std::string(kErrInvalidArgument),
                                 "Unsupported format '" + format_str +
                                     "'; expected 'auto', 'png_fast', 'png', or 'jpeg'")));
        return;
    }

    const CaptureFormat effective_format =
        ResolveEffectiveFormat(*format, *delivery, pipeline_config_.default_file_format);
    if (effective_format == CaptureFormat::Jpeg && !IsJpegEncoderAvailable()) {
        BeginWriteJson(slot, nlohmann::json(mcp::MakeProviderError(
                                 std::string(kErrScreenshotFailed),
                                 "JPEG format requested, but prism-captured lacks libturbojpeg")));
        return;
    }

    CaptureRequestDto req;
    req.op = PRISM_CAPTURE_OP_CAPTURE;
    req.output = mcp::GetJsonString(args, "output").value_or("");
    req.delivery = std::string(CaptureDeliveryName(*delivery));
    req.format = std::string(CaptureFormatName(*format));
    req.max_width = mcp::GetJsonU32(args, "max_width").value_or(0U);
    req.jpeg_quality = mcp::GetJsonU32(args, "jpeg_quality").value_or(85U);
    req.overlay_cursor = mcp::GetJsonBool(args, "overlay_cursor", true);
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
        BeginWriteJson(slot, nlohmann::json(mcp::MakeProviderError(
                                 std::string(kErrScreenshotFailed), std::move(diag))));
    }
}

void CaptureServer::DispatchMcpOverview(ClientSlot &slot)
{
    const PipelineStats stats = pipeline_.Stats();
    const McpCaptureOverviewDto dto{
        true,
        stats.jpeg_available,
        stats.active_workers,
        stats.retained_limit,
        stats.total_captures,
        stats.coalesced_hits,
        std::string(CaptureFormatName(pipeline_config_.default_file_format)),
    };

    mcp::ProviderOverviewReplyDto reply;
    reply.ok = true;
    reply.fragment = {{"capture", nlohmann::json(dto)}};
    reply.summary_vars = {{"capture_state", "connected"}};
    BeginWriteJson(slot, nlohmann::json(reply));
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
        if (slot->mcp_mode) {
            BeginWriteJson(*slot, nlohmann::json(BuildMcpCaptureReply(item.reply)));
        } else {
            BeginWriteReply(*slot, item.reply);
        }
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
