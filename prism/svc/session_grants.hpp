#pragma once

#include "prism/protocols/file_chooser.hpp"
#include "prism/svc/service_module.hpp"

#include <cstdint>
#include <deque>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace prism::svc {

struct ResolvedFileGrant {
    std::filesystem::path path;
    bool is_directory{false};
    bool writable{false};
    bool allow_create{false};
};

class SessionGrantStore {
public:
    std::optional<proto::file_chooser::GrantedFileItem>
    IssueGrant(ClientId owner_client_id, const std::string &owner_app_id, std::uint32_t owner_pid,
               const std::filesystem::path &raw_abs_path, bool expect_directory, bool writable,
               bool allow_create);

    bool ResolveGrant(const PeerIdentity &peer, ClientId client_id, std::string_view grant_id,
                      std::string_view sub_path, bool require_write, bool require_directory,
                      ResolvedFileGrant &out) const;

    void RevokeClient(ClientId client_id);
    void RevokePid(std::uint32_t pid);

private:
    struct GrantRecord {
        std::string grant_id;
        ClientId owner_client_id{0};
        std::string owner_app_id;
        std::uint32_t owner_pid{0};
        std::filesystem::path canonical_path;
        bool is_directory{false};
        bool writable{false};
        bool allow_create{false};
    };

    void EvictExcessForClientLocked(ClientId client_id);

    static constexpr std::size_t kMaxGrantsPerClient = 256U;
    mutable std::mutex mutex_;
    std::unordered_map<std::string, GrantRecord> grants_;
    std::unordered_map<ClientId, std::deque<std::string>> client_order_;
};

bool PathWithinCanonicalRoot(const std::filesystem::path &candidate,
                             const std::filesystem::path &canonical_root);

bool ReadFileNoFollowBounded(const std::filesystem::path &path, std::size_t max_bytes,
                             std::string &out_content, std::uint64_t &out_mtime_ms,
                             Status &out_status);

std::uint64_t QueryFileMtimeMs(const std::filesystem::path &path) noexcept;

bool WriteFileAtomicallySafe(const std::filesystem::path &target, std::string_view content,
                             bool create_parents, bool reject_symlink_target);

} // namespace prism::svc
