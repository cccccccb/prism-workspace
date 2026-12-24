#include "peer_authority.hpp"

#include <charconv>
#include <fstream>
#include <limits>
#include <string_view>
#include <unistd.h>
#include <utility>

namespace prism::svc {

namespace {

bool MatchesCanonicalBinary(const std::filesystem::path &candidate,
                            std::span<const std::filesystem::path> allowlist)
{
    std::error_code ec;
    const auto canon_candidate = std::filesystem::weakly_canonical(candidate, ec);
    if (ec || canon_candidate.empty()) {
        return false;
    }

    for (const auto &entry : allowlist) {
        std::error_code entry_ec;
        const auto canon_entry = std::filesystem::weakly_canonical(entry, entry_ec);
        if (!entry_ec && !canon_entry.empty() && canon_entry == canon_candidate) {
            return true;
        }
    }
    return false;
}

std::optional<std::uint64_t> ParseStartTicksFromStat(std::string_view stat_line) noexcept
{
    // Field 2 (comm) is wrapped in parentheses and may contain spaces or parens.
    // Find the final ')' so subsequent space-delimited fields begin cleanly at field 3 (state).
    const std::size_t rparen = stat_line.rfind(')');
    if (rparen == std::string_view::npos || rparen + 2U >= stat_line.size()) {
        return std::nullopt;
    }

    // Field 22 (starttime) is index 19 relative to field 3 (0-based: field 3 -> 0, ..., field 22 ->
    // 19).
    constexpr std::size_t kStartTimeFieldOffset = 19U;
    std::size_t pos = rparen + 2U;
    for (std::size_t field = 0; field < kStartTimeFieldOffset; ++field) {
        const std::size_t space = stat_line.find(' ', pos);
        if (space == std::string_view::npos) {
            return std::nullopt;
        }
        pos = space + 1U;
    }

    const std::size_t end = stat_line.find(' ', pos);
    const std::string_view token =
        end == std::string_view::npos ? stat_line.substr(pos) : stat_line.substr(pos, end - pos);
    if (token.empty()) {
        return std::nullopt;
    }

    std::uint64_t ticks = 0;
    const auto [ptr, ec] = std::from_chars(token.data(), token.data() + token.size(), ticks);
    if (ec != std::errc{} || ptr != token.data() + token.size()) {
        return std::nullopt;
    }
    return ticks;
}

} // namespace

std::optional<std::filesystem::path> ReadProcessExePath(std::uint32_t pid)
{
    if (pid <= 1U) {
        return std::nullopt;
    }

    const std::string link_path = "/proc/" + std::to_string(pid) + "/exe";
    std::vector<char> buf(4096U, '\0');
    const ssize_t n = ::readlink(link_path.c_str(), buf.data(), buf.size() - 1U);
    if (n <= 0 || static_cast<std::size_t>(n) >= buf.size() - 1U) {
        return std::nullopt;
    }

    buf[static_cast<std::size_t>(n)] = '\0';
    return std::filesystem::path(buf.data());
}

std::optional<std::uint64_t> ReadProcessStartTicks(std::uint32_t pid)
{
    if (pid <= 1U) {
        return std::nullopt;
    }

    std::ifstream input("/proc/" + std::to_string(pid) + "/stat");
    if (!input) {
        return std::nullopt;
    }

    std::string line;
    if (!std::getline(input, line)) {
        return std::nullopt;
    }
    return ParseStartTicksFromStat(line);
}

PeerTrustTier ClassifyPeerTrust(std::uint32_t peer_uid, std::uint32_t own_uid,
                                const std::optional<std::filesystem::path> &peer_exe,
                                std::span<const std::filesystem::path> authority_binaries,
                                std::span<const std::filesystem::path> dev_binaries,
                                std::span<const std::filesystem::path> portal_binaries,
                                std::span<const std::filesystem::path> shell_plugin_binaries,
                                std::span<const std::filesystem::path> compositor_binaries)
{
    if (peer_uid != own_uid || !peer_exe) {
        return PeerTrustTier::Unregistered;
    }
    if (MatchesCanonicalBinary(*peer_exe, authority_binaries)) {
        return PeerTrustTier::TrustedAuthority;
    }
    if (MatchesCanonicalBinary(*peer_exe, compositor_binaries)) {
        return PeerTrustTier::TrustedCompositor;
    }
    if (MatchesCanonicalBinary(*peer_exe, portal_binaries)) {
        return PeerTrustTier::TrustedPortal;
    }
    if (MatchesCanonicalBinary(*peer_exe, shell_plugin_binaries)) {
        return PeerTrustTier::TrustedShellPlugin;
    }
    if (MatchesCanonicalBinary(*peer_exe, dev_binaries)) {
        return PeerTrustTier::TrustedDevClient;
    }
    return PeerTrustTier::Unregistered;
}

bool WorkerIdentityRegistry::Register(const proto::broker::RegisterWorker &req)
{
    if (req.worker_pid <= 1U || req.app_id.empty() || req.capabilities.size() > 64U) {
        return false;
    }

    const auto start_ticks = ReadProcessStartTicks(req.worker_pid);
    if (!start_ticks) {
        return false;
    }

    if (records_.size() >= kMaxEntries) {
        PruneExitedLocked();
        if (records_.size() >= kMaxEntries) {
            return false;
        }
    }

    RegisteredWorkerRecord record;
    record.pid = req.worker_pid;
    record.proc_start_ticks = *start_ticks;
    record.app_id = req.app_id;
    record.capabilities = req.capabilities;
    record.privileged = req.privileged;
    records_.insert_or_assign(req.worker_pid, std::move(record));
    return true;
}

bool WorkerIdentityRegistry::Revoke(std::uint32_t pid)
{
    return records_.erase(pid) > 0U;
}

const RegisteredWorkerRecord *WorkerIdentityRegistry::LookupLive(std::uint32_t pid,
                                                                 std::uint64_t live_start_ticks)
{
    const auto it = records_.find(pid);
    if (it == records_.end()) {
        return nullptr;
    }
    if (live_start_ticks == 0U || it->second.proc_start_ticks != live_start_ticks) {
        // Stale entry from a recycled PID; evict immediately.
        records_.erase(it);
        return nullptr;
    }
    return &it->second;
}

void WorkerIdentityRegistry::PruneExitedLocked()
{
    for (auto it = records_.begin(); it != records_.end();) {
        const auto live_ticks = ReadProcessStartTicks(it->first);
        if (!live_ticks || *live_ticks != it->second.proc_start_ticks) {
            it = records_.erase(it);
        } else {
            ++it;
        }
    }
}

} // namespace prism::svc
