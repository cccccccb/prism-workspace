#pragma once

#include "prism/protocols/broker.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace prism::svc {

struct RegisteredWorkerRecord {
    std::uint32_t pid{0};
    std::uint64_t proc_start_ticks{0};
    std::string app_id;
    std::vector<std::string> capabilities;
    bool privileged{false};
};

std::optional<std::filesystem::path> ReadProcessExePath(std::uint32_t pid);
std::optional<std::uint64_t> ReadProcessStartTicks(std::uint32_t pid);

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
