#include "input_server_p.hpp"

#include "prism/mcp/provider_dto.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace prism::input {

namespace {

constexpr const char *kEnvXdgRuntimeDir = "XDG_RUNTIME_DIR";
constexpr const char *kEnvInputSocket = "PRISM_INPUT_SOCKET";
constexpr std::size_t kMaxWireBytes = 2U * 1024U * 1024U;
constexpr std::size_t kMaxClipboardReadBytes = 1024U * 1024U;
constexpr std::uint64_t kClientDeadlineNs = 3000000000ULL;
constexpr int kStartupConnectTimeoutMs = 300;
constexpr std::string_view kErrInvalidArgument = "invalid_argument";
constexpr std::string_view kErrInputFailed = "input_failed";
constexpr std::string_view kErrClipboardFailed = "clipboard_failed";

std::uint64_t MonotonicNs() noexcept
{
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(InputClock::now().time_since_epoch())
            .count());
}

bool VerifySameUidPeer(int fd) noexcept
{
    struct ucred cred{};
    socklen_t len = sizeof(cred);
    if (::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) != 0) {
        return false;
    }
    return cred.uid == ::getuid();
}

} // namespace

std::filesystem::path ResolveInputSocketPath(const std::filesystem::path &override_path)
{
    if (!override_path.empty()) {
        return override_path;
    }
    if (const char *env = std::getenv(kEnvInputSocket); env && env[0] != '\0') {
        return std::filesystem::path(env);
    }
    if (const char *xdg = std::getenv(kEnvXdgRuntimeDir); xdg && xdg[0] != '\0') {
        return std::filesystem::path(xdg) / "prism" / "input.sock";
    }
    return std::filesystem::path("/tmp/prism-input-" + std::to_string(::getuid()) + ".sock");
}

void InputServer::ClientSlot::CloseClipboardPipe() noexcept
{
    if (clip_pipe_fd >= 0) {
        ::close(clip_pipe_fd);
        clip_pipe_fd = -1;
    }
    clip_mime.clear();
    clip_buf.clear();
    clip_deadline_ns = 0;
}

void InputServer::ClientSlot::Close() noexcept
{
    CloseClipboardPipe();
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

InputServer::InputServer(std::filesystem::path socket_path, std::string wayland_display)
    : socket_path_(ResolveInputSocketPath(socket_path)), driver_(std::move(wayland_display))
{
}

InputServer::~InputServer()
{
    Stop();
}

bool InputServer::Start(std::string *diagnostic)
{
    if (listen_fd_ >= 0) {
        return true;
    }

    const std::filesystem::path parent = socket_path_.parent_path();
    if (!parent.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(parent, ec);
        if (ec) {
            if (diagnostic) {
                *diagnostic = "Failed to create socket directory '" + parent.string() + "'";
            }
            return false;
        }
        ::chmod(parent.c_str(), 0700);
    }

    ::unlink(socket_path_.c_str());

    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        if (diagnostic) {
            *diagnostic = "socket() failed: " + std::string(std::strerror(errno));
        }
        return false;
    }

    struct sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    const std::string path_str = socket_path_.string();
    if (path_str.size() >= sizeof(addr.sun_path)) {
        ::close(fd);
        if (diagnostic) {
            *diagnostic = "Input socket path exceeds UNIX_PATH_MAX";
        }
        return false;
    }
    std::memcpy(addr.sun_path, path_str.c_str(), path_str.size() + 1U);

    if (::bind(fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0) {
        ::close(fd);
        if (diagnostic) {
            *diagnostic = "bind() failed on '" + path_str + "': " + std::strerror(errno);
        }
        return false;
    }

    ::chmod(path_str.c_str(), 0600);
    if (::listen(fd, static_cast<int>(kMaxClients)) != 0) {
        ::close(fd);
        ::unlink(path_str.c_str());
        if (diagnostic) {
            *diagnostic = "listen() failed: " + std::string(std::strerror(errno));
        }
        return false;
    }

    listen_fd_ = fd;
    (void)driver_.EnsureConnected(kStartupConnectTimeoutMs, nullptr);
    return true;
}

void InputServer::Stop() noexcept
{
    for (auto &slot : clients_) {
        slot.Close();
    }

    driver_.Disconnect();

    if (listen_fd_ >= 0) {
        ::close(listen_fd_);
        listen_fd_ = -1;
    }

    if (!socket_path_.empty()) {
        ::unlink(socket_path_.c_str());
    }
}

InputServer::ClientSlot *InputServer::FindFreeSlot() noexcept
{
    for (auto &slot : clients_) {
        if (!slot.Active()) {
            return &slot;
        }
    }
    return nullptr;
}

void InputServer::AcceptPending(std::uint64_t now_ns)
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
        slot->phase = ClientPhase::Reading;
        slot->read_buf.clear();
        slot->write_buf.clear();
        slot->write_offset = 0;
        slot->deadline_ns = now_ns + kClientDeadlineNs;
    }
}

void InputServer::BeginWriteJson(ClientSlot &slot, const nlohmann::json &payload)
{
    std::string encoded = payload.dump();
    if (encoded.size() + 1U > kMaxWireBytes) {
        encoded =
            nlohmann::json(mcp::MakeProviderError(std::string(kErrInputFailed),
                                                  "Input/clipboard reply exceeded 2 MiB wire cap"))
                .dump();
    }
    encoded.push_back('\n');
    slot.write_buf = std::move(encoded);
    slot.write_offset = 0;
    slot.phase = ClientPhase::Writing;
    ProcessWrite(slot);
}

void InputServer::ProcessRead(ClientSlot &slot)
{
    char buf[4096];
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
        if (slot.read_buf.size() + static_cast<std::size_t>(n) > kMaxWireBytes) {
            BeginWriteJson(slot, nlohmann::json(mcp::MakeProviderError(
                                     std::string(kErrInvalidArgument),
                                     "Input request exceeded 2 MiB wire limit")));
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

void InputServer::ProcessClipboardPipeRead(ClientSlot &slot, std::uint64_t now_ns)
{
    if (!slot.Active() || slot.phase != ClientPhase::PendingClipboardRead ||
        slot.clip_pipe_fd < 0) {
        return;
    }

    char buf[4096];
    while (true) {
        const ssize_t n = ::read(slot.clip_pipe_fd, buf, sizeof(buf));
        if (n > 0) {
            if (slot.clip_buf.size() + static_cast<std::size_t>(n) > kMaxClipboardReadBytes) {
                slot.CloseClipboardPipe();
                BeginWriteJson(slot, nlohmann::json(mcp::MakeProviderError(
                                         std::string(kErrClipboardFailed),
                                         "Clipboard content exceeded 1 MiB safety limit")));
                return;
            }
            slot.clip_buf.append(buf, static_cast<std::size_t>(n));
            continue;
        }
        if (n == 0) {
            std::string mime = std::move(slot.clip_mime);
            std::string text = std::move(slot.clip_buf);
            CompleteClipboardRead(slot, true, std::move(mime), std::move(text));
            return;
        }
        if (errno == EINTR) {
            continue;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            if (now_ns >= slot.clip_deadline_ns) {
                slot.CloseClipboardPipe();
                BeginWriteJson(slot, nlohmann::json(mcp::MakeProviderError(
                                         std::string(kErrClipboardFailed),
                                         "Timed out receiving clipboard data from owner")));
            }
            return;
        }
        slot.CloseClipboardPipe();
        BeginWriteJson(slot,
                       nlohmann::json(mcp::MakeProviderError(std::string(kErrClipboardFailed),
                                                             "read() failed on clipboard pipe")));
        return;
    }
}

void InputServer::ProcessWrite(ClientSlot &slot) noexcept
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

int InputServer::Run(const std::atomic<bool> &stop_flag)
{
    enum class PollKind : std::uint8_t {
        ClientSocket,
        ClientClipPipe,
        ActiveClipSend,
    };

    struct PollTag {
        PollKind kind;
        std::size_t index;
    };

    std::vector<pollfd> fds;
    std::vector<PollTag> tags;
    fds.reserve(kMaxClients * 2U + 12U);
    tags.reserve(kMaxClients * 2U + 12U);

    while (!stop_flag.load(std::memory_order_acquire)) {
        fds.clear();
        tags.clear();
        fds.push_back({listen_fd_, POLLIN, 0});

        DisplayPrepareState wl_state;
        std::size_t wl_poll_idx = 0;
        if (driver_.DisplayFd() >= 0) {
            wl_state = driver_.PrepareDisplayRead();
            if (wl_state.prepared) {
                wl_poll_idx = fds.size();
                const short ev = static_cast<short>(POLLIN | (wl_state.need_pollout ? POLLOUT : 0));
                fds.push_back({driver_.DisplayFd(), ev, 0});
            }
        }

        const std::uint64_t now_ns = MonotonicNs();
        int timeout_ms = 500;
        const std::size_t tag_base = fds.size();

        for (std::size_t i = 0; i < driver_.ActiveSends().size(); ++i) {
            const auto &send = driver_.ActiveSends()[i];
            if (now_ns >= send.deadline_ns) {
                timeout_ms = 0;
            } else {
                const std::uint64_t rem = ((send.deadline_ns - now_ns) + 999999ULL) / 1000000ULL;
                timeout_ms =
                    std::min(timeout_ms, static_cast<int>(std::min<std::uint64_t>(rem, 500ULL)));
            }
            fds.push_back({send.fd, POLLOUT, 0});
            tags.push_back({PollKind::ActiveClipSend, i});
        }

        for (std::size_t i = 0; i < clients_.size(); ++i) {
            const auto &slot = clients_[i];
            if (!slot.Active()) {
                continue;
            }

            const std::uint64_t next_dl =
                (slot.phase == ClientPhase::PendingClipboardRead && slot.clip_deadline_ns > 0)
                    ? std::min(slot.deadline_ns, slot.clip_deadline_ns)
                    : slot.deadline_ns;
            if (now_ns >= next_dl) {
                timeout_ms = 0;
            } else {
                const std::uint64_t rem = ((next_dl - now_ns) + 999999ULL) / 1000000ULL;
                timeout_ms =
                    std::min(timeout_ms, static_cast<int>(std::min<std::uint64_t>(rem, 500ULL)));
            }

            if (slot.phase == ClientPhase::PendingClipboardRead) {
                if (slot.clip_pipe_fd >= 0) {
                    fds.push_back({slot.clip_pipe_fd, POLLIN, 0});
                    tags.push_back({PollKind::ClientClipPipe, i});
                }
            } else {
                const short ev =
                    static_cast<short>(slot.phase == ClientPhase::Reading ? POLLIN : POLLOUT);
                fds.push_back({slot.fd, ev, 0});
                tags.push_back({PollKind::ClientSocket, i});
            }
        }

        const int rc = ::poll(fds.data(), fds.size(), timeout_ms);
        if (rc < 0) {
            if (wl_state.prepared) {
                driver_.CancelDisplayRead();
            }
            if (errno == EINTR) {
                continue;
            }
            return 1;
        }

        if (wl_state.prepared) {
            const short wl_rev = fds[wl_poll_idx].revents;
            if ((wl_rev & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
                driver_.CancelDisplayRead();
                driver_.Disconnect();
            } else if ((wl_rev & POLLIN) != 0) {
                (void)driver_.ReadAndDispatchEvents();
            } else {
                driver_.CancelDisplayRead();
                if ((wl_rev & POLLOUT) != 0) {
                    bool would_block = false;
                    (void)driver_.FlushDisplayNonBlocking(would_block);
                }
            }
        }

        const std::uint64_t after_ns = MonotonicNs();
        driver_.PumpActiveSends(after_ns);

        for (std::size_t idx = 0; idx < tags.size(); ++idx) {
            const auto &tag = tags[idx];
            if (tag.kind == PollKind::ActiveClipSend) {
                continue;
            }

            ClientSlot &slot = clients_[tag.index];
            if (!slot.Active()) {
                continue;
            }

            const short revents = fds[tag_base + idx].revents;
            if (tag.kind == PollKind::ClientClipPipe) {
                if ((revents & (POLLIN | POLLHUP | POLLERR | POLLNVAL)) != 0 ||
                    after_ns >= slot.clip_deadline_ns) {
                    ProcessClipboardPipeRead(slot, after_ns);
                }
                continue;
            }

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

} // namespace prism::input
