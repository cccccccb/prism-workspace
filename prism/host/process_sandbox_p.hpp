#pragma once

#include "prism/launch/package.hpp"

#include <array>
#include <filesystem>
#include <string>
#include <string_view>

namespace prism::host {

struct ProcessSandboxConfig {
    launch::SandboxProfile profile{launch::SandboxProfile::App};
    std::filesystem::path package_root;
    std::filesystem::path font_path;
    std::filesystem::path wayland_socket;
    std::filesystem::path prismd_socket;
    std::filesystem::path inspect_dir;
    bool allow_network{false};
};

struct SandboxStatus {
    bool no_new_privs{false};
    bool namespace_active{false};
    bool net_isolated{false};
    bool seccomp_active{false};
    bool landlock_active{false};
    int landlock_abi{0};
};

// Applies irreversible kernel-enforced layered sandboxing:
//   - SandboxProfile::System: PR_SET_NO_NEW_PRIVS only.
//   - SandboxProfile::App:
//       Layer 1 (mandatory): User + Mount + IPC (+ Net unless allow_network) namespaces +
//                            pivot_root minimal read-only rootfs.
//       Layer 0 (mandatory): PR_SET_NO_NEW_PRIVS.
//       Layer 3 (optional):  Landlock LSM defense-in-depth when supported by the kernel.
//       Layer 2 (mandatory): Native Seccomp-BPF syscall filter (applied last).
// Fail-closed on any mandatory layer error.
bool ApplyProcessSandbox(const ProcessSandboxConfig &config, SandboxStatus *status,
                         std::string *diagnostic);

namespace detail {

// Shared read-only and device allowlists kept as a single source of truth across
// Layer 1 (Mount Namespace) and Layer 3 (optional Landlock) so they never drift.
inline constexpr std::array<const char *, 4> kSystemExecDirs = {{
    "/usr",
    "/lib",
    "/lib64",
    "/lib32",
}};

inline constexpr std::array<const char *, 8> kSystemReadOnlyDirs = {{
    "/etc/fonts",
    "/etc/ssl/certs",
    "/etc/glvnd",
    "/etc/vulkan",
    "/etc/OpenCL",
    "/var/cache/fontconfig",
    "/sys/dev/char",
    "/sys/devices",
}};

inline constexpr std::array<const char *, 4> kSystemReadOnlyFiles = {{
    "/etc/ld.so.cache",
    "/etc/localtime",
    "/etc/nsswitch.conf",
    "/etc/resolv.conf",
}};

inline constexpr std::array<const char *, 4> kCharDeviceFiles = {{
    "/dev/null",
    "/dev/zero",
    "/dev/urandom",
    "/dev/random",
}};

inline constexpr std::array<const char *, 2> kProcReadOnlyFiles = {{
    "/proc/cpuinfo",
    "/proc/meminfo",
}};

inline constexpr std::array<const char *, 3> kPrismResourceEnvDirs = {{
    "PRISM_THEME_ROOT",
    "PRISM_MOTION_ROOT",
    "PRISM_ICON_ROOT",
}};

inline constexpr std::array<const char *, 5> kPrismAssetSubdirs = {{
    "themes",
    "motions",
    "icons",
    "ui",
    "assets",
}};

template <typename Fn> bool ForEachColonPath(const char *env_value, Fn &&fn)
{
    if (!env_value || !*env_value) {
        return true;
    }

    std::string_view remaining(env_value);
    while (!remaining.empty()) {
        const std::size_t sep = remaining.find(':');
        const std::string_view entry =
            (sep == std::string_view::npos) ? remaining : remaining.substr(0, sep);
        if (!entry.empty() && !fn(std::filesystem::path(entry))) {
            return false;
        }
        if (sep == std::string_view::npos) {
            break;
        }
        remaining.remove_prefix(sep + 1U);
    }

    return true;
}

bool ApplyNamespaceJail(const ProcessSandboxConfig &config, const std::filesystem::path &self_exe,
                        SandboxStatus *status, std::string *diagnostic);

bool ApplyOptionalLandlock(const ProcessSandboxConfig &config,
                           const std::filesystem::path &self_exe, SandboxStatus *status,
                           std::string *diagnostic);

bool ApplySeccompFilter(SandboxStatus *status, std::string *diagnostic);

} // namespace detail

} // namespace prism::host
