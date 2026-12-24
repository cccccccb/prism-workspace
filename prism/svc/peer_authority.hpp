#pragma once

#include "prism/protocols/broker.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace prism::svc {

enum class PeerTrustTier : std::uint8_t {
    Unregistered = 0,
    TrustedDevClient = 1,
    TrustedAuthority = 2,
    TrustedPortal = 3,
    TrustedShellPlugin = 4,
    TrustedCompositor = 5,
};

struct RegisteredWorkerRecord {
    std::uint32_t pid{0};
    std::uint64_t proc_start_ticks{0};
    std::string app_id;
    std::vector<std::string> capabilities;
    bool privileged{false};
};

std::optional<std::filesystem::path> ReadProcessExePath(std::uint32_t pid);
std::optional<std::uint64_t> ReadProcessStartTicks(std::uint32_t pid);

PeerTrustTier ClassifyPeerTrust(std::uint32_t peer_uid, std::uint32_t own_uid,
                                const std::optional<std::filesystem::path> &peer_exe,
                                std::span<const std::filesystem::path> authority_binaries,
                                std::span<const std::filesystem::path> dev_binaries,
                                std::span<const std::filesystem::path> portal_binaries = {},
                                std::span<const std::filesystem::path> shell_plugin_binaries = {},
                                std::span<const std::filesystem::path> compositor_binaries = {});

class WorkerIdentityRegistry {
public:
    bool Register(const proto::broker::RegisterWorker &req);
    bool Revoke(std::uint32_t pid);
    const RegisteredWorkerRecord *LookupLive(std::uint32_t pid, std::uint64_t live_start_ticks);

private:
    void PruneExitedLocked();

    static constexpr std::size_t kMaxEntries = 512;
    std::unordered_map<std::uint32_t, RegisteredWorkerRecord> records_;
};

} // namespace prism::svc
