#include "process_sandbox_p.hpp"

#include <array>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <sys/prctl.h>

namespace prism::host {

namespace {

constexpr std::array<const char *, 6> kSensitiveAppEnvVars = {{
    "PRISMSOCK",
    "PRISM_CAPTURE_SOCKET",
    "PRISM_INPUT_SOCKET",
    "HOME",
    "SSH_AUTH_SOCK",
    "DBUS_SESSION_BUS_ADDRESS",
}};

void StripSensitiveAppEnv() noexcept
{
    for (const char *var : kSensitiveAppEnvVars) {
        (void)::unsetenv(var);
    }
}

bool EnableNoNewPrivs(SandboxStatus *status, std::string *diagnostic)
{
    if (::prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) {
        if (diagnostic) {
            *diagnostic = "prctl(PR_SET_NO_NEW_PRIVS) failed: " + std::string(std::strerror(errno));
        }
        return false;
    }

    if (status) {
        status->no_new_privs = true;
    }
    return true;
}

std::filesystem::path ResolveSelfExecutable()
{
    std::error_code ec;
    return std::filesystem::canonical("/proc/self/exe", ec);
}

} // namespace

bool ApplyProcessSandbox(const ProcessSandboxConfig &config, SandboxStatus *status,
                         std::string *diagnostic)
{
    if (status) {
        *status = SandboxStatus{};
    }

    if (config.profile == launch::SandboxProfile::System) {
        return EnableNoNewPrivs(status, diagnostic);
    }

    const std::filesystem::path self_exe = ResolveSelfExecutable();
    StripSensitiveAppEnv();

    if (!detail::ApplyNamespaceJail(config, self_exe, status, diagnostic)) {
        return false;
    }

    if (!EnableNoNewPrivs(status, diagnostic)) {
        return false;
    }

    if (!detail::ApplyOptionalLandlock(config, self_exe, status, diagnostic)) {
        return false;
    }

    return detail::ApplySeccompFilter(status, diagnostic);
}

} // namespace prism::host
