#pragma once

#include "prism/svc/protocol.hpp"

#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prism::svc {

class ScopedFd {
public:
    ScopedFd() noexcept = default;

    explicit ScopedFd(int fd) noexcept : fd_(fd)
    {
    }

    ~ScopedFd() noexcept;

    ScopedFd(const ScopedFd &) = delete;
    ScopedFd &operator=(const ScopedFd &) = delete;

    ScopedFd(ScopedFd &&other) noexcept;
    ScopedFd &operator=(ScopedFd &&other) noexcept;

    int Get() const noexcept
    {
        return fd_;
    }

    explicit operator bool() const noexcept
    {
        return fd_ >= 0;
    }

    int Release() noexcept;
    void Reset(int fd = -1) noexcept;

    static ScopedFd Duplicate(int fd) noexcept;

private:
    int fd_{-1};
};

std::filesystem::path ResolveDefaultSocketPath();
bool SetNonBlockingCloexec(int fd) noexcept;
bool QueryPeerCredentials(int fd, std::uint32_t &pid, std::uint32_t &uid,
                          std::uint32_t &gid) noexcept;

class UdsConnection {
public:
    explicit UdsConnection(ScopedFd fd);
    ~UdsConnection();

    UdsConnection(const UdsConnection &) = delete;
    UdsConnection &operator=(const UdsConnection &) = delete;

    int Fd() const noexcept
    {
        return fd_.Get();
    }

    bool Closed() const noexcept
    {
        return closed_;
    }

    bool HasPendingWrite() const noexcept
    {
        return !outgoing_.empty();
    }

    bool QueueFrame(const Frame &frame);
    bool FlushWrites();
    bool ReadAvailable(std::vector<Frame> &out_frames);

private:
    struct OutgoingPacket {
        std::vector<std::uint8_t> bytes;
        std::size_t sent{0};
        ScopedFd fd;
    };

    void ResetIncoming() noexcept;

    ScopedFd fd_;
    bool closed_{false};

    std::vector<std::uint8_t> incoming_header_;
    FrameHeader current_header_{};
    bool header_ready_{false};
    std::vector<std::uint8_t> incoming_payload_;
    ScopedFd incoming_fd_;

    std::deque<OutgoingPacket> outgoing_;
};

class WorkerPool {
public:
    explicit WorkerPool(std::size_t thread_count = 2, std::size_t max_queue = 256);
    ~WorkerPool();

    WorkerPool(const WorkerPool &) = delete;
    WorkerPool &operator=(const WorkerPool &) = delete;

    int CompletionFd() const noexcept;
    bool Submit(std::function<void()> work, std::function<void()> on_complete);
    void DrainCompletions();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class ServiceClientConnection {
public:
    using ReplyCallback = std::function<void(const Frame &)>;
    using EventCallback = std::function<void(const Frame &)>;
    using FrameCallback = std::function<void(const Frame &)>;

    ServiceClientConnection();
    ~ServiceClientConnection();

    ServiceClientConnection(const ServiceClientConnection &) = delete;
    ServiceClientConnection &operator=(const ServiceClientConnection &) = delete;

    bool Connect(const std::filesystem::path &socket_path = {});
    void Disconnect() noexcept;

    bool Connected() const noexcept;
    int Fd() const noexcept;
    bool HasPendingWrite() const noexcept;

    void SetHandlers(ReplyCallback on_reply, EventCallback on_event);
    void SetProviderHandlers(FrameCallback on_call, FrameCallback on_cancel,
                             FrameCallback on_subscribe, FrameCallback on_unsubscribe);

    std::uint64_t SendCall(ServiceId service, std::uint32_t method_id,
                           std::span<const std::uint8_t> payload, std::uint8_t flags,
                           int attached_fd = -1);
    bool SendReply(std::uint64_t req_id, ServiceId service, std::uint32_t method_id, Status status,
                   std::span<const std::uint8_t> payload, std::uint8_t flags, int attached_fd = -1);
    bool SendCancel(std::uint64_t req_id);
    std::uint64_t SendSubscribe(ServiceId service, std::uint32_t topic_id,
                                std::span<const std::uint8_t> filter_payload, std::uint8_t flags);
    bool SendUnsubscribe(std::uint64_t sub_id);
    bool SendEvent(std::uint64_t sub_id, ServiceId service, std::uint32_t topic_id,
                   std::span<const std::uint8_t> payload, std::uint8_t flags, int attached_fd = -1);

    bool Pump(int timeout_ms = 0);
    bool Flush();

private:
    void HandleIncomingFrame(const Frame &frame);

    std::unique_ptr<UdsConnection> conn_;
    std::uint64_t next_id_{1};
    ReplyCallback on_reply_;
    EventCallback on_event_;
    FrameCallback on_call_;
    FrameCallback on_cancel_;
    FrameCallback on_subscribe_;
    FrameCallback on_unsubscribe_;
};

} // namespace prism::svc
