#include "trust_policy.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <nlohmann/json.hpp>
#include <string_view>
#include <utility>

namespace prism::svc {

namespace {

constexpr std::size_t kMaxPolicyFileBytes = 64U * 1024U;
constexpr std::size_t kMaxTokenLength = 64U;
constexpr std::size_t kMaxCapabilitiesPerPrincipal = 64U;
constexpr std::size_t kMaxPrincipals = 256U;
constexpr std::string_view kBinDirPrefix = "${bin_dir}/";

struct TrustPolicyFileDto {
    std::string principal_id;
    std::string executable;
    std::vector<std::string> capabilities;
    bool lock_context{true};
};

bool ValidToken(std::string_view value) noexcept
{
    if (value.empty() || value.size() > kMaxTokenLength) {
        return false;
    }
    for (const char ch : value) {
        const auto uch = static_cast<unsigned char>(ch);
        if (!std::isalnum(uch) && ch != '.' && ch != '_' && ch != '-') {
            return false;
        }
    }
    return true;
}

bool IsInsideDirectory(const std::filesystem::path &candidate,
                       const std::filesystem::path &root) noexcept
{
    auto root_it = root.begin();
    auto cand_it = candidate.begin();
    for (; root_it != root.end(); ++root_it, ++cand_it) {
        if (cand_it == candidate.end() || *cand_it != *root_it) {
            return false;
        }
    }
    return true;
}

bool HasParentTraversal(const std::filesystem::path &path) noexcept
{
    for (const auto &part : path) {
        if (part == "..") {
            return true;
        }
    }
    return false;
}

std::optional<std::filesystem::path> ExpandExecutable(std::string_view raw,
                                                      const std::filesystem::path &bin_dir)
{
    if (raw.empty()) {
        return std::nullopt;
    }

    std::filesystem::path resolved;
    if (raw.starts_with(kBinDirPrefix)) {
        if (bin_dir.empty() || !bin_dir.is_absolute()) {
            return std::nullopt;
        }
        const std::filesystem::path rel(raw.substr(kBinDirPrefix.size()));
        if (rel.empty() || rel.is_absolute() || HasParentTraversal(rel)) {
            return std::nullopt;
        }
        resolved = bin_dir / rel;
    } else {
        const std::filesystem::path abs(raw);
        if (!abs.is_absolute() || HasParentTraversal(abs)) {
            return std::nullopt;
        }
        resolved = abs;
    }

    std::error_code ec;
    const auto canonical = std::filesystem::weakly_canonical(resolved, ec);
    if (ec || canonical.empty() || !canonical.is_absolute()) {
        return std::nullopt;
    }
    return canonical;
}

bool ParsePolicyDto(const nlohmann::json &json, TrustPolicyFileDto &out, std::string &err)
{
    if (!json.is_object()) {
        err = "trust policy root must be a JSON object";
        return false;
    }
    if (!json.contains("principal_id") || !json["principal_id"].is_string() ||
        !json.contains("executable") || !json["executable"].is_string() ||
        !json.contains("capabilities") || !json["capabilities"].is_array()) {
        err = "missing required fields (principal_id, executable, capabilities)";
        return false;
    }

    out.principal_id = json["principal_id"].get<std::string>();
    out.executable = json["executable"].get<std::string>();
    out.capabilities.clear();
    out.capabilities.reserve(json["capabilities"].size());
    for (const auto &cap : json["capabilities"]) {
        if (!cap.is_string()) {
            err = "capabilities entries must be strings";
            return false;
        }
        out.capabilities.push_back(cap.get<std::string>());
    }

    if (json.contains("lock_context")) {
        if (!json["lock_context"].is_boolean()) {
            err = "lock_context must be a boolean";
            return false;
        }
        out.lock_context = json["lock_context"].get<bool>();
    } else {
        out.lock_context = true;
    }
    return true;
}

bool LoadPolicyFile(const std::filesystem::path &file, const std::filesystem::path &canon_root,
                    const std::filesystem::path &bin_dir, TrustedPrincipal &out, std::string &err)
{
    std::error_code ec;
    const auto canon_file = std::filesystem::canonical(file, ec);
    if (ec || !IsInsideDirectory(canon_file, canon_root)) {
        err = "policy file escapes trust directory";
        return false;
    }
    if (!std::filesystem::is_regular_file(canon_file, ec) || ec) {
        err = "policy entry is not a regular file";
        return false;
    }
    const auto size = std::filesystem::file_size(canon_file, ec);
    if (ec || size == 0U || size > kMaxPolicyFileBytes) {
        err = "policy file size out of bounds";
        return false;
    }

    std::ifstream input(canon_file, std::ios::binary);
    if (!input) {
        err = "failed to open policy file";
        return false;
    }

    nlohmann::json parsed;
    try {
        input >> parsed;
    } catch (const std::exception &ex) {
        err = std::string("invalid JSON: ") + ex.what();
        return false;
    }

    TrustPolicyFileDto dto;
    if (!ParsePolicyDto(parsed, dto, err)) {
        return false;
    }

    const auto expanded_exe = ExpandExecutable(dto.executable, bin_dir);
    if (!expanded_exe) {
        err = "invalid executable path '" + dto.executable + "'";
        return false;
    }

    out.principal_id = std::move(dto.principal_id);
    out.executable = *expanded_exe;
    out.capabilities = std::move(dto.capabilities);
    out.lock_context = dto.lock_context;
    return true;
}

} // namespace

bool TrustPolicyTable::AddPrincipal(TrustedPrincipal principal, std::string *error)
{
    if (by_exe_.size() >= kMaxPrincipals) {
        if (error) {
            *error = "trust policy principal limit exceeded";
        }
        return false;
    }
    if (!ValidToken(principal.principal_id)) {
        if (error) {
            *error = "invalid principal_id '" + principal.principal_id + "'";
        }
        return false;
    }
    if (principal.capabilities.size() > kMaxCapabilitiesPerPrincipal) {
        if (error) {
            *error = "too many capabilities on '" + principal.principal_id + "'";
        }
        return false;
    }
    for (const auto &cap : principal.capabilities) {
        if (!ValidToken(cap)) {
            if (error) {
                *error = "invalid capability '" + cap + "' on '" + principal.principal_id + "'";
            }
            return false;
        }
    }

    std::error_code ec;
    const auto canon_exe = std::filesystem::weakly_canonical(principal.executable, ec);
    if (ec || canon_exe.empty() || !canon_exe.is_absolute()) {
        if (error) {
            *error = "invalid canonical executable on '" + principal.principal_id + "'";
        }
        return false;
    }

    const std::string key = canon_exe.string();
    if (principal_ids_.contains(principal.principal_id)) {
        if (error) {
            *error = "duplicate principal_id '" + principal.principal_id + "'";
        }
        return false;
    }
    if (by_exe_.contains(key)) {
        if (error) {
            *error = "duplicate executable '" + key + "'";
        }
        return false;
    }

    principal.executable = canon_exe;
    principal_ids_.insert(principal.principal_id);
    by_exe_.emplace(key, std::move(principal));
    return true;
}

bool TrustPolicyTable::LoadDirectory(const std::filesystem::path &dir,
                                     const std::filesystem::path &bin_dir, std::string *error)
{
    std::error_code ec;
    const auto canon_dir = std::filesystem::canonical(dir, ec);
    if (ec || !std::filesystem::is_directory(canon_dir, ec) || ec) {
        if (error) {
            *error = "trust directory unavailable: '" + dir.string() + "'";
        }
        return false;
    }

    std::vector<std::filesystem::path> files;
    for (const auto &entry : std::filesystem::directory_iterator(canon_dir, ec)) {
        if (ec) {
            if (error) {
                *error = "failed iterating trust directory: '" + canon_dir.string() + "'";
            }
            return false;
        }
        if (entry.path().extension() == ".json") {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());

    for (const auto &file : files) {
        TrustedPrincipal principal;
        std::string file_err;
        if (!LoadPolicyFile(file, canon_dir, bin_dir, principal, file_err)) {
            if (error) {
                *error = file.filename().string() + ": " + file_err;
            }
            return false;
        }
        if (!AddPrincipal(std::move(principal), &file_err)) {
            if (error) {
                *error = file.filename().string() + ": " + file_err;
            }
            return false;
        }
    }
    return true;
}

const TrustedPrincipal *
TrustPolicyTable::Match(std::uint32_t peer_uid, std::uint32_t own_uid,
                        const std::optional<std::filesystem::path> &peer_exe) const
{
    if (peer_uid != own_uid || !peer_exe) {
        return nullptr;
    }

    std::error_code ec;
    const auto canon = std::filesystem::weakly_canonical(*peer_exe, ec);
    if (ec || canon.empty()) {
        return nullptr;
    }

    const auto it = by_exe_.find(canon.string());
    return it == by_exe_.end() ? nullptr : &it->second;
}

} // namespace prism::svc
