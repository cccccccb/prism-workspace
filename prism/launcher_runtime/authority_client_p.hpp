#pragma once

#include "prism/launch/package.hpp"
#include "prism/svc/transport.hpp"

#include <sys/types.h>

namespace prism::launcher::detail {

// Synchronous, bounded UDS client used exclusively by prism-launcher to bind
// and revoke authoritative worker PID identities in prismd before WorkerBind.
class PrismdAuthorityClient {
public:
    PrismdAuthorityClient() = default;
    ~PrismdAuthorityClient();

    PrismdAuthorityClient(const PrismdAuthorityClient &) = delete;
    PrismdAuthorityClient &operator=(const PrismdAuthorityClient &) = delete;

    bool RegisterWorker(pid_t pid, const launch::AppManifest &manifest,
                        launch::SandboxProfile granted_profile);
    void RevokeWorker(pid_t pid);

private:
    bool EnsureConnected();
    bool CallSync(std::uint32_t method_id, const std::vector<std::uint8_t> &payload, int timeout_ms,
                  svc::Status &out_status);

    svc::ServiceClientConnection conn_;
};

} // namespace prism::launcher::detail
