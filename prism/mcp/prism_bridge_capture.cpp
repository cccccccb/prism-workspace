#include "mcp_protocol.hpp"

#include "prism/capture/capture_contract.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <utility>

namespace prism::mcp {

namespace {

constexpr int kCaptureRpcTimeoutMs = 4000;
constexpr std::size_t kMaxCaptureReplyBytes = 10U * 1024U * 1024U;

using Clock = std::chrono::steady_clock;

static int RemainingMs(Clock::time_point deadline) noexcept
{
    const auto now = Clock::now();
    if (now >= deadline) {
        return 0;
    }

    const auto diff = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
    return static_cast<int>(std::max<std::int64_t>(1, diff));
}

static bool WaitFdReady(int fd, short events, Clock::time_point deadline, std::string *diagnostic)
{
    while (true) {
        const int rem = RemainingMs(deadline);
        if (rem <= 0) {
            if (diagnostic) {
                *diagnostic = "Timed out waiting for prism-captured response";
            }
            return false;
        }

        pollfd pfd{fd, events, 0};
        const int rc = ::poll(&pfd, 1, rem);
        if (rc < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (diagnostic) {
                *diagnostic =
                    "poll() failed on capture socket: " + std::string(std::strerror(errno));
            }
            return false;
        }

        if (rc == 0) {
            if (diagnostic) {
                *diagnostic = "Timed out waiting for prism-captured response";
            }
            return false;
        }

        if ((pfd.revents & (POLLERR | POLLNVAL)) != 0) {
            if (diagnostic) {
                *diagnostic = "prism-captured closed socket with error";
            }
            return false;
        }

        return true;
    }
}

static bool ConnectNonBlocking(int fd, const struct sockaddr_un &addr, Clock::time_point deadline,
                               std::string_view sock_str, std::string *diagnostic)
{
    if (::connect(fd, reinterpret_cast<const struct sockaddr *>(&addr), sizeof(addr)) == 0) {
        return true;
    }

    if (errno != EINPROGRESS) {
        if (diagnostic) {
            *diagnostic = "Cannot connect to prism-captured at '" + std::string(sock_str) +
                          "': " + std::strerror(errno);
        }
        return false;
    }

    if (!WaitFdReady(fd, POLLOUT, deadline, diagnostic)) {
        return false;
    }

    int sock_err = 0;
    socklen_t len = sizeof(sock_err);
    if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &sock_err, &len) != 0 || sock_err != 0) {
        if (diagnostic) {
            *diagnostic = "Cannot connect to prism-captured at '" + std::string(sock_str) +
                          "': " + std::strerror(sock_err != 0 ? sock_err : errno);
        }
        return false;
    }

    return true;
}

static bool SendAllBounded(int fd, std::string_view payload, Clock::time_point deadline,
                           std::string *diagnostic)
{
    std::size_t sent = 0;
    while (sent < payload.size()) {
        if (!WaitFdReady(fd, POLLOUT, deadline, diagnostic)) {
            return false;
        }

        const ssize_t n =
            ::send(fd, payload.data() + sent, payload.size() - sent, MSG_NOSIGNAL | MSG_DONTWAIT);
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
                continue;
            }
            if (diagnostic) {
                *diagnostic = "Failed sending request to prism-captured";
            }
            return false;
        }

        if (n == 0) {
            if (diagnostic) {
                *diagnostic = "prism-captured closed connection during send";
            }
            return false;
        }

        sent += static_cast<std::size_t>(n);
    }

    return true;
}

static bool ReadLineBounded(int fd, Clock::time_point deadline, std::string &out,
                            std::string *diagnostic)
{
    out.clear();
    char buf[8192];

    while (true) {
        if (!WaitFdReady(fd, POLLIN, deadline, diagnostic)) {
            return false;
        }

        const ssize_t n = ::read(fd, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
                continue;
            }
            if (diagnostic) {
                *diagnostic =
                    "Failed reading prism-captured reply: " + std::string(std::strerror(errno));
            }
            return false;
        }

        if (n == 0) {
            break;
        }

        if (out.size() + static_cast<std::size_t>(n) > kMaxCaptureReplyBytes) {
            if (diagnostic) {
                *diagnostic = "prism-captured reply exceeded 10 MiB safety cap";
            }
            return false;
        }

        out.append(buf, static_cast<std::size_t>(n));
        if (const std::size_t nl = out.find('\n'); nl != std::string::npos) {
            out.resize(nl);
            break;
        }
    }

    return !out.empty();
}

} // namespace

capture::CaptureReplyDto PrismBridge::RequestCapture(const capture::CaptureRequestDto &request)
{
    capture::CaptureReplyDto reply;
    const std::filesystem::path sock_path =
        capture::ResolveCaptureSocketPath(config_.capture_socket);
    const std::string sock_str = sock_path.string();

    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        reply.error = "Failed to create AF_UNIX socket: " + std::string(std::strerror(errno));
        return reply;
    }

    svc::ScopedFd guard(fd);
    const Clock::time_point deadline =
        Clock::now() + std::chrono::milliseconds(kCaptureRpcTimeoutMs);

    struct sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (sock_str.size() >= sizeof(addr.sun_path)) {
        reply.error = "Capture socket path exceeds UNIX_PATH_MAX";
        return reply;
    }
    std::memcpy(addr.sun_path, sock_str.c_str(), sock_str.size() + 1U);

    if (!ConnectNonBlocking(fd, addr, deadline, sock_str, &reply.error)) {
        return reply;
    }

    const std::string payload = nlohmann::json(request).dump() + "\n";
    if (!SendAllBounded(fd, payload, deadline, &reply.error)) {
        return reply;
    }

    std::string raw_reply;
    if (!ReadLineBounded(fd, deadline, raw_reply, &reply.error)) {
        if (reply.error.empty()) {
            reply.error = "Empty reply from prism-captured";
        }
        return reply;
    }

    const auto parsed = nlohmann::json::parse(raw_reply, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
        reply.error = "Invalid JSON response from prism-captured";
        return reply;
    }

    try {
        reply = parsed.get<capture::CaptureReplyDto>();
    } catch (const std::exception &error) {
        reply.ok = false;
        reply.error = error.what();
    }

    return reply;
}

} // namespace prism::mcp
