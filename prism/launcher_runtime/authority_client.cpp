#include "authority_client_p.hpp"

#include "prism/protocols/broker.hpp"
#include "prism/protocols/launcher_descriptor.hpp"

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

PrismdAuthorityClient::PrismdAuthorityClient() : provider_host_(conn_)
{
}

PrismdAuthorityClient::~PrismdAuthorityClient()
{
    conn_.Disconnect();
}

void PrismdAuthorityClient::SetLaunchHandler(LaunchHandler handler)
{
    launch_handler_ = std::move(handler);
}

int PrismdAuthorityClient::Fd() const noexcept
{
    return conn_.Fd();
}

bool PrismdAuthorityClient::HasPendingWrite() const noexcept
{
    return conn_.HasPendingWrite();
}

void PrismdAuthorityClient::Pump()
{
    if (!conn_.Connected()) {
        service_registered_ = false;
        return;
    }

    if (!conn_.Pump(0)) {
        conn_.Disconnect();
        service_registered_ = false;
    }
}

bool PrismdAuthorityClient::EnsureConnected()
{
    if (conn_.Connected()) {
        return true;
    }

    service_registered_ = false;
    const auto path = svc::ResolveDefaultSocketPath();
    if (!conn_.Connect(path)) {
        return false;
    }
    conn_.SetHandlers(EventNoop{}, EventNoop{});
    return true;
}

void PrismdAuthorityClient::RegisterLauncherService()
{
    if (service_registered_ || !launch_handler_ || !conn_.Connected()) {
        return;
    }

    const std::uint64_t req_id =
        provider_host_.RegisterService(proto::launcher::BuildRegisterServiceRequest(), this);
    if (req_id != 0U) {
        conn_.Flush();
        service_registered_ = true;
    }
}

bool PrismdAuthorityClient::EnsureServiceRegistered()
{
    if (!EnsureConnected()) {
        return false;
    }
    RegisterLauncherService();
    return service_registered_;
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
    RegisterLauncherService();

    SingleCallOutcome outcome =
        SendAndAwaitReply(conn_, method_id, payload, timeout_ms, out_status);
    if (outcome == SingleCallOutcome::TransportBroken) {
        conn_.Disconnect();
        service_registered_ = false;
        // A persistent UDS connection may have gone stale if prismd restarted between launches.
        // Reconnect once only when the failed call reused a previously open socket.
        if (reused_existing && EnsureConnected()) {
            RegisterLauncherService();
            outcome = SendAndAwaitReply(conn_, method_id, payload, timeout_ms, out_status);
            if (outcome == SingleCallOutcome::TransportBroken) {
                conn_.Disconnect();
                service_registered_ = false;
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

void PrismdAuthorityClient::HandleCall(const svc::ProviderCallContext &ctx)
{
    if (ctx.method_id != static_cast<std::uint32_t>(proto::launcher::Method::LaunchApp)) {
        ctx.ReplyError(svc::Status::NotFound, "Unknown launcher method");
        return;
    }

    proto::launcher::LaunchApp req;
    if (!proto::DecodeDto(ctx.payload, req) || req.app_id.empty()) {
        ctx.ReplyError(svc::Status::InvalidArgument, "app_id is required");
        return;
    }

    if (!launch_handler_) {
        ctx.ReplyError(svc::Status::Unavailable, "Launcher runtime handler not attached");
        return;
    }

    std::uint64_t job_id = 0U;
    svc::Status status = svc::Status::Ok;
    std::string detail;
    if (!launch_handler_(req.app_id, job_id, status, detail)) {
        ctx.ReplyError(status, detail.empty() ? "Application launch rejected" : detail);
        return;
    }

    ctx.ReplyDto(proto::launcher::LaunchAppReply{true, job_id});
}

} // namespace prism::launcher::detail
