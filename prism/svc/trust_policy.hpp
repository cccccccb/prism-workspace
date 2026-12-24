#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace prism::svc {

struct TrustedPrincipal {
    std::string principal_id;
    std::filesystem::path executable;
    std::vector<std::string> capabilities;
    bool lock_context{true};
};

class TrustPolicyTable {
public:
    bool LoadDirectory(const std::filesystem::path &dir, const std::filesystem::path &bin_dir,
                       std::string *error = nullptr);
    bool AddPrincipal(TrustedPrincipal principal, std::string *error = nullptr);

    const TrustedPrincipal *Match(std::uint32_t peer_uid, std::uint32_t own_uid,
                                  const std::optional<std::filesystem::path> &peer_exe) const;

    std::size_t Size() const noexcept
    {
        return by_exe_.size();
    }

    void Clear() noexcept
    {
        by_exe_.clear();
        principal_ids_.clear();
    }

private:
    std::unordered_map<std::string, TrustedPrincipal> by_exe_;
    std::unordered_set<std::string> principal_ids_;
};

} // namespace prism::svc
