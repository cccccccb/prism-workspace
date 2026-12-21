#include "authority_client_p.hpp"

#include "prism/protocols/broker.hpp"

#include <chrono>
#include <iostream>
#include <utility>

namespace prism::launcher::detail {

namespace {

constexpr int kRegisterTimeoutMs = 250;
constexpr int kRevokeTimeoutMs = 100;

enum class SingleCallOutcome : std::uint8_t {
    Replied,
    TransportBroken,
    TimedOut,
};

struct ReplyCollector {
    std::uint64_t target_id{0};
    bool *done{nullptr};
    svc::Status *status{nullptr};

    void operator()(const svc::Frame &frame) const noexcept
    {
        if (frame.header.req_id == target_id && done && status) {
            *status = static_cast<svc::Status>(frame.header.status_code);
            *done = true;
        }
    }
};

struct EventNoop {
    void operator()(const svc::Frame &) const noexcept
    {
    }
};

SingleCallOutcome SendAndAwaitReply(svc::ServiceClientConnection &conn, std::uint32_t method_id,
                                    const std::vector<std::uint8_t> &payload, int timeout_ms,
                                    svc::Status &out_status)
{
    const std::uint64_t req_id =
        conn.SendCall(proto::broker::kServiceId, method_id, payload,
                      static_cast<std::uint8_t>(svc::FrameFlags::JsonDto), -1);
    if (req_id == 0U) {
        return SingleCallOutcome::TransportBroken;
    }

    bool done = false;
    svc::Status status = svc::Status::Unavailable;
    conn.SetHandlers(ReplyCollector{req_id, &done, &status}, EventNoop{});

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    bool transport_ok = true;
    while (!done && std::chrono::steady_clock::now() < deadline) {
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                                   deadline - std::chrono::steady_clock::now())
                                   .count();
        const int wait_ms = remaining > 0 ? static_cast<int>(remaining) : 1;
        if (!conn.Pump(wait_ms)) {
            transport_ok = false;
            break;
        }
    }

    conn.SetHandlers(EventNoop{}, EventNoop{});
    if (done) {
        out_status = status;
        return SingleCallOutcome::Replied;
    }
    return transport_ok ? SingleCallOutcome::TimedOut : SingleCallOutcome::TransportBroken;
}

} // namespace

PrismdAuthorityClient::~PrismdAuthorityClient()
{
    conn_.Disconnect();
}

bool PrismdAuthorityClient::EnsureConnected()
{
    if (conn_.Connected()) {
        return true;
    }

    const auto path = svc::ResolveDefaultSocketPath();
    return conn_.Connect(path);
}

bool PrismdAuthorityClient::CallSync(std::uint32_t method_id,
                                     const std::vector<std::uint8_t> &payload, int timeout_ms,
                                     svc::Status &out_status)
{
    out_status = svc::Status::Unavailable;
    const bool reused_existing = conn_.Connected();
    if (!EnsureConnected()) {
        return false;
    }

    SingleCallOutcome outcome =
        SendAndAwaitReply(conn_, method_id, payload, timeout_ms, out_status);
    if (outcome == SingleCallOutcome::TransportBroken) {
        conn_.Disconnect();
        // A persistent UDS connection may have gone stale if prismd restarted between launches.
        // Reconnect once only when the failed call reused a previously open socket.
        if (reused_existing && EnsureConnected()) {
            outcome = SendAndAwaitReply(conn_, method_id, payload, timeout_ms, out_status);
            if (outcome == SingleCallOutcome::TransportBroken) {
                conn_.Disconnect();
            }
        }
    }
    return outcome == SingleCallOutcome::Replied;
}

bool PrismdAuthorityClient::RegisterWorker(pid_t pid, const launch::AppManifest &manifest,
                                           launch::SandboxProfile granted_profile)
{
    if (pid <= 1) {
        return false;
    }

    proto::broker::RegisterWorker req;
    req.worker_pid = static_cast<std::uint32_t>(pid);
    req.app_id = manifest.app_id;
    req.capabilities = manifest.capabilities;
    req.privileged = (granted_profile == launch::SandboxProfile::System);

    svc::Status status = svc::Status::Unavailable;
    const bool ok =
        CallSync(static_cast<std::uint32_t>(proto::broker::Method::RegisterWorkerIdentity),
                 proto::EncodeDto(req), kRegisterTimeoutMs, status);
    if (!ok || status != svc::Status::Ok) {
        std::cerr << "launcher authority registration skipped/failed pid=" << pid
                  << " app=" << manifest.app_id << " status=" << static_cast<std::uint32_t>(status)
                  << std::endl;
        return false;
    }
    return true;
}

void PrismdAuthorityClient::RevokeWorker(pid_t pid)
{
    if (pid <= 1 || !conn_.Connected()) {
        return;
    }

    proto::broker::RevokeWorker req{static_cast<std::uint32_t>(pid)};
    svc::Status status = svc::Status::Unavailable;
    (void)CallSync(static_cast<std::uint32_t>(proto::broker::Method::RevokeWorkerIdentity),
                   proto::EncodeDto(req), kRevokeTimeoutMs, status);
}

} // namespace prism::launcher::detail
