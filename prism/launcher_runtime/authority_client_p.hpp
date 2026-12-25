#pragma once

#include "prism/launch/package.hpp"
#include "prism/protocols/presets.hpp"
#include "prism/svc/service_provider.hpp"
#include "prism/svc/transport.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <sys/types.h>

namespace prism::launcher::detail {

// Persistent UDS client used by prism-launcher both to bind/revoke authoritative
// worker PID identities in prismd and to expose the dynamic `prism.launcher`
// service for `prism.apps.launch` execution.
class PrismdAuthorityClient final : public svc::IServiceProviderHandler {
public:
    using LaunchHandler =
        std::function<bool(std::string_view, std::uint64_t &, svc::Status &, std::string &)>;

    PrismdAuthorityClient();
    ~PrismdAuthorityClient() override;

    PrismdAuthorityClient(const PrismdAuthorityClient &) = delete;
    PrismdAuthorityClient &operator=(const PrismdAuthorityClient &) = delete;

    void SetLaunchHandler(LaunchHandler handler);
    bool EnsureServiceRegistered();
    int Fd() const noexcept;
    bool HasPendingWrite() const noexcept;
    void Pump();

    bool RegisterWorker(pid_t pid, const std::string &app_id,
                        const std::vector<std::string> &granted_capabilities);
    void RevokeWorker(pid_t pid);
    bool GetPreset(std::string_view preset_id, proto::presets::WorkspacePreset &out_preset);

    void HandleCall(const svc::ProviderCallContext &ctx) override;

private:
    bool EnsureConnected();
    void RegisterLauncherService();
    bool CallSync(svc::ServiceId service_id, std::uint32_t method_id,
                  const std::vector<std::uint8_t> &payload, int timeout_ms, svc::Status &out_status,
                  std::vector<std::uint8_t> *out_reply = nullptr);

    svc::ServiceClientConnection conn_;
    svc::ServiceProviderHost provider_host_;
    LaunchHandler launch_handler_;
    bool service_registered_{false};
};

} // namespace prism::launcher::detail
