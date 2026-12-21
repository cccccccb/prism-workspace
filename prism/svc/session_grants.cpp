#include "session_grants.hpp"
#include "prism/svc/xdg_mime.hpp"

#include <array>
#include <cerrno>
#include <chrono>
#include <fcntl.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace prism::svc {

namespace {

std::uint64_t StatMtimeMs(const struct stat &st) noexcept
{
    return static_cast<std::uint64_t>(st.st_mtim.tv_sec) * 1000ULL +
           static_cast<std::uint64_t>(st.st_mtim.tv_nsec) / 1000000ULL;
}

bool FillRandomBytes(std::span<std::uint8_t> out)
{
    std::size_t filled = 0;
    while (filled < out.size()) {
        const ssize_t n = ::getrandom(out.data() + filled, out.size() - filled, 0);
        if (n > 0) {
            filled += static_cast<std::size_t>(n);
            continue;
        }
        if (errno == EINTR) {
            continue;
        }
        break;
    }
    if (filled == out.size()) {
        return true;
    }

    ScopedFd urandom(::open("/dev/urandom", O_RDONLY | O_CLOEXEC));
    if (!urandom) {
        return false;
    }
    while (filled < out.size()) {
        const ssize_t n = ::read(urandom.Get(), out.data() + filled, out.size() - filled);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) {
                continue;
            }
            return false;
        }
        filled += static_cast<std::size_t>(n);
    }
    return true;
}

std::string GenerateGrantToken()
{
    std::array<std::uint8_t, 16> raw{};
    if (!FillRandomBytes(raw)) {
        return {};
    }

    static constexpr char kHex[] = "0123456789abcdef";
    std::string token;
    token.reserve(raw.size() * 2U);
    for (const std::uint8_t byte : raw) {
        token.push_back(kHex[(byte >> 4U) & 0x0FU]);
        token.push_back(kHex[byte & 0x0FU]);
    }
    return token;
}

bool ValidRelativeSubPath(std::string_view sub_path)
{
    if (sub_path.size() > 1024U || sub_path.find('\0') != std::string_view::npos) {
        return false;
    }

    const std::filesystem::path rel(sub_path);
    if (rel.is_absolute()) {
        return false;
    }

    for (const auto &part : rel) {
        if (part == "..") {
            return false;
        }
    }
    return true;
}

bool CanonicalizeGrantTarget(const std::filesystem::path &raw_abs_path, bool expect_directory,
                             bool allow_create, std::filesystem::path &out_canonical,
                             struct stat &out_st, bool &out_exists)
{
    out_exists = false;
    if (raw_abs_path.empty() || !raw_abs_path.is_absolute()) {
        return false;
    }

    const std::string raw_str = raw_abs_path.string();
    if (raw_str.size() > 4096U || raw_str.find('\0') != std::string::npos) {
        return false;
    }

    std::error_code ec;
    if (!allow_create || std::filesystem::exists(raw_abs_path, ec)) {
        const auto canon = std::filesystem::canonical(raw_abs_path, ec);
        if (ec || !canon.is_absolute()) {
            return false;
        }
        if (::lstat(canon.c_str(), &out_st) != 0) {
            return false;
        }
        if (S_ISLNK(out_st.st_mode)) {
            return false;
        }
        if (expect_directory ? !S_ISDIR(out_st.st_mode) : !S_ISREG(out_st.st_mode)) {
            return false;
        }
        out_canonical = canon;
        out_exists = true;
        return true;
    }

    if (expect_directory || !raw_abs_path.has_parent_path()) {
        return false;
    }

    const std::string filename = raw_abs_path.filename().string();
    if (filename.empty() || filename == "." || filename == ".." ||
        filename.find('/') != std::string::npos) {
        return false;
    }

    const auto canon_parent = std::filesystem::canonical(raw_abs_path.parent_path(), ec);
    if (ec || !canon_parent.is_absolute() || !std::filesystem::is_directory(canon_parent, ec)) {
        return false;
    }

    const std::filesystem::path candidate = canon_parent / filename;
    if (::lstat(candidate.c_str(), &out_st) == 0) {
        if (S_ISLNK(out_st.st_mode) || !S_ISREG(out_st.st_mode)) {
            return false;
        }
        out_exists = true;
    }

    out_canonical = candidate;
    return true;
}

} // namespace

bool PathWithinCanonicalRoot(const std::filesystem::path &candidate,
                             const std::filesystem::path &canonical_root)
{
    std::error_code ec;
    const auto canon_target = std::filesystem::weakly_canonical(candidate, ec);
    if (ec || !canon_target.is_absolute()) {
        return false;
    }

    auto r_it = canonical_root.begin();
    auto t_it = canon_target.begin();
    for (; r_it != canonical_root.end(); ++r_it, ++t_it) {
        if (t_it == canon_target.end() || *r_it != *t_it) {
            return false;
        }
    }
    return true;
}

std::optional<proto::file_chooser::GrantedFileItem>
SessionGrantStore::IssueGrant(ClientId owner_client_id, const std::string &owner_app_id,
                              std::uint32_t owner_pid, const std::filesystem::path &raw_abs_path,
                              bool expect_directory, bool writable, bool allow_create)
{
    if (owner_client_id == 0U || owner_app_id.empty() || owner_pid == 0U) {
        return std::nullopt;
    }

    std::filesystem::path canonical_path;
    struct stat st{};
    bool exists = false;
    if (!CanonicalizeGrantTarget(raw_abs_path, expect_directory, allow_create, canonical_path, st,
                                 exists)) {
        return std::nullopt;
    }

    const std::string token = GenerateGrantToken();
    if (token.empty()) {
        return std::nullopt;
    }

    proto::file_chooser::GrantedFileItem dto;
    dto.grant_id = token;
    dto.display_name = canonical_path.filename().string();
    if (dto.display_name.empty()) {
        dto.display_name = canonical_path.string();
    }
    dto.mime_type = DetectXdgMimeType(canonical_path, expect_directory, exists);
    dto.size_bytes = (exists && S_ISREG(st.st_mode) && st.st_size > 0)
                         ? static_cast<std::uint64_t>(st.st_size)
                         : 0ULL;
    dto.mtime_ms = exists ? StatMtimeMs(st) : 0ULL;
    dto.is_directory = expect_directory;
    dto.writable = writable;

    std::lock_guard<std::mutex> lock(mutex_);
    GrantRecord record;
    record.grant_id = token;
    record.owner_client_id = owner_client_id;
    record.owner_app_id = owner_app_id;
    record.owner_pid = owner_pid;
    record.canonical_path = std::move(canonical_path);
    record.is_directory = expect_directory;
    record.writable = writable;
    record.allow_create = allow_create;

    grants_.emplace(token, std::move(record));
    client_order_[owner_client_id].push_back(token);
    EvictExcessForClientLocked(owner_client_id);
    return dto;
}

bool SessionGrantStore::ResolveGrant(const PeerIdentity &peer, ClientId client_id,
                                     std::string_view grant_id, std::string_view sub_path,
                                     bool require_write, bool require_directory,
                                     ResolvedFileGrant &out) const
{
    if (grant_id.empty() || grant_id.size() > 64U) {
        return false;
    }

    GrantRecord record;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = grants_.find(std::string(grant_id));
        if (it == grants_.end()) {
            return false;
        }
        record = it->second;
    }

    if (record.owner_client_id != client_id || record.owner_app_id != peer.app_id ||
        record.owner_pid != peer.pid) {
        return false;
    }
    if (require_write && !record.writable) {
        return false;
    }
    if (require_directory && !record.is_directory) {
        return false;
    }

    if (!record.is_directory) {
        if (!sub_path.empty()) {
            return false;
        }

        std::error_code ec;
        const auto live_parent =
            std::filesystem::canonical(record.canonical_path.parent_path(), ec);
        if (ec || live_parent != record.canonical_path.parent_path()) {
            return false;
        }

        struct stat st{};
        if (::lstat(record.canonical_path.c_str(), &st) == 0) {
            if (S_ISLNK(st.st_mode) || S_ISDIR(st.st_mode)) {
                return false;
            }
        }

        out.path = record.canonical_path;
        out.is_directory = false;
        out.writable = record.writable;
        out.allow_create = record.allow_create;
        return true;
    }

    if (sub_path.empty()) {
        out.path = record.canonical_path;
        out.is_directory = true;
        out.writable = record.writable;
        out.allow_create = false;
        return true;
    }

    if (!ValidRelativeSubPath(sub_path)) {
        return false;
    }

    const std::filesystem::path candidate = record.canonical_path / std::filesystem::path(sub_path);
    if (!PathWithinCanonicalRoot(candidate, record.canonical_path)) {
        return false;
    }

    std::error_code dir_ec;
    out.path = candidate;
    out.is_directory = std::filesystem::is_directory(candidate, dir_ec);
    out.writable = record.writable;
    out.allow_create = record.writable;
    return true;
}

void SessionGrantStore::RevokeClient(ClientId client_id)
{
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = client_order_.find(client_id);
    if (it == client_order_.end()) {
        return;
    }

    for (const auto &token : it->second) {
        grants_.erase(token);
    }
    client_order_.erase(it);
}

void SessionGrantStore::RevokePid(std::uint32_t pid)
{
    if (pid == 0U) {
        return;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    for (auto it = grants_.begin(); it != grants_.end();) {
        if (it->second.owner_pid == pid) {
            it = grants_.erase(it);
        } else {
            ++it;
        }
    }

    for (auto it = client_order_.begin(); it != client_order_.end();) {
        auto &queue = it->second;
        while (!queue.empty() && !grants_.contains(queue.front())) {
            queue.pop_front();
        }
        if (queue.empty()) {
            it = client_order_.erase(it);
        } else {
            ++it;
        }
    }
}

void SessionGrantStore::EvictExcessForClientLocked(ClientId client_id)
{
    auto &queue = client_order_[client_id];
    while (queue.size() > kMaxGrantsPerClient) {
        grants_.erase(queue.front());
        queue.pop_front();
    }
}

bool ReadFileNoFollowBounded(const std::filesystem::path &path, std::size_t max_bytes,
                             std::string &out_content, std::uint64_t &out_mtime_ms,
                             Status &out_status)
{
    ScopedFd fd(::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
    if (!fd) {
        out_status =
            (errno == ELOOP || errno == EACCES) ? Status::PermissionDenied : Status::NotFound;
        return false;
    }

    struct stat st{};
    if (::fstat(fd.Get(), &st) != 0 || !S_ISREG(st.st_mode)) {
        out_status = Status::InvalidArgument;
        return false;
    }

    if (st.st_size < 0 || static_cast<std::size_t>(st.st_size) > max_bytes) {
        out_status = Status::InvalidArgument;
        return false;
    }

    out_content.clear();
    out_content.reserve(static_cast<std::size_t>(st.st_size));

    std::array<char, 16384> chunk{};
    while (true) {
        const ssize_t n = ::read(fd.Get(), chunk.data(), chunk.size());
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            out_status = Status::InternalError;
            return false;
        }
        if (n == 0) {
            break;
        }
        if (out_content.size() + static_cast<std::size_t>(n) > max_bytes) {
            out_status = Status::InvalidArgument;
            return false;
        }
        out_content.append(chunk.data(), static_cast<std::size_t>(n));
    }

    out_mtime_ms = StatMtimeMs(st);
    out_status = Status::Ok;
    return true;
}

std::uint64_t QueryFileMtimeMs(const std::filesystem::path &path) noexcept
{
    struct stat st{};
    if (::lstat(path.c_str(), &st) != 0) {
        return 0ULL;
    }
    return StatMtimeMs(st);
}

bool WriteFileAtomicallySafe(const std::filesystem::path &target, std::string_view content,
                             bool create_parents, bool reject_symlink_target)
{
    std::error_code ec;
    if (create_parents && target.has_parent_path()) {
        std::filesystem::create_directories(target.parent_path(), ec);
        if (ec) {
            return false;
        }
    }

    mode_t mode = 0644;
    struct stat existing{};
    if (::lstat(target.c_str(), &existing) == 0) {
        if (reject_symlink_target && (S_ISLNK(existing.st_mode) || !S_ISREG(existing.st_mode))) {
            return false;
        }
        mode = existing.st_mode & 0777;
    }

    const auto now_ns = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path temp_path =
        target.string() + ".prismtmp." + std::to_string(::getpid()) + "." + std::to_string(now_ns);

    ScopedFd fd(
        ::open(temp_path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, mode));
    if (!fd) {
        return false;
    }

    std::size_t written = 0;
    while (written < content.size()) {
        const ssize_t n = ::write(fd.Get(), content.data() + written, content.size() - written);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            ::unlink(temp_path.c_str());
            return false;
        }
        written += static_cast<std::size_t>(n);
    }

    if (::fsync(fd.Get()) != 0) {
        ::unlink(temp_path.c_str());
        return false;
    }

    fd.Reset();
    if (::rename(temp_path.c_str(), target.c_str()) != 0) {
        ::unlink(temp_path.c_str());
        return false;
    }

    return true;
}

} // namespace prism::svc
