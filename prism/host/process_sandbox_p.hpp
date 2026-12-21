#pragma once

#include "prism/launch/package.hpp"

#include <filesystem>
#include <string>

namespace prism::host {

struct ProcessSandboxConfig {
    launch::SandboxProfile profile{launch::SandboxProfile::App};
    std::filesystem::path package_root;
    std::filesystem::path font_path;
    std::filesystem::path wayland_socket;
    std::filesystem::path prismd_socket;
    std::filesystem::path inspect_dir;
    bool allow_no_landlock{false};
};

// Applies irreversible kernel-enforced process sandboxing (PR_SET_NO_NEW_PRIVS +
// Linux Landlock LSM for SandboxProfile::App). Fail-closed on any kernel error
// unless allow_no_landlock is explicitly enabled and the kernel returns ENOSYS/EOPNOTSUPP.
bool ApplyProcessSandbox(const ProcessSandboxConfig &config, std::string *diagnostic);

} // namespace prism::host
