#include "process_sandbox_p.hpp"

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <string_view>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#if __has_include(<linux/landlock.h>)
#include <linux/landlock.h>
#else
// Linux generic UAPI fallback for cross-compile sysroots whose kernel headers
// predate Landlock while targeting Linux 5.13+ kernels.
struct landlock_ruleset_attr {
    std::uint64_t handled_access_fs;
    std::uint64_t handled_access_net;
};

enum landlock_rule_type {
    LANDLOCK_RULE_PATH_BENEATH = 1,
};

struct landlock_path_beneath_attr {
    std::uint64_t allowed_access;
    std::int32_t parent_fd;
} __attribute__((packed));

#define LANDLOCK_CREATE_RULESET_VERSION (1U << 0)
#define LANDLOCK_ACCESS_FS_EXECUTE (1ULL << 0)
#define LANDLOCK_ACCESS_FS_WRITE_FILE (1ULL << 1)
#define LANDLOCK_ACCESS_FS_READ_FILE (1ULL << 2)
#define LANDLOCK_ACCESS_FS_READ_DIR (1ULL << 3)
#define LANDLOCK_ACCESS_FS_REMOVE_DIR (1ULL << 4)
#define LANDLOCK_ACCESS_FS_REMOVE_FILE (1ULL << 5)
#define LANDLOCK_ACCESS_FS_MAKE_CHAR (1ULL << 6)
#define LANDLOCK_ACCESS_FS_MAKE_DIR (1ULL << 7)
#define LANDLOCK_ACCESS_FS_MAKE_REG (1ULL << 8)
#define LANDLOCK_ACCESS_FS_MAKE_SOCK (1ULL << 9)
#define LANDLOCK_ACCESS_FS_MAKE_FIFO (1ULL << 10)
#define LANDLOCK_ACCESS_FS_MAKE_BLOCK (1ULL << 11)
#define LANDLOCK_ACCESS_FS_MAKE_SYM (1ULL << 12)
#define LANDLOCK_ACCESS_FS_REFER (1ULL << 13)
#define LANDLOCK_ACCESS_FS_TRUNCATE (1ULL << 14)
#define LANDLOCK_ACCESS_FS_IOCTL_DEV (1ULL << 15)
#endif

#ifndef __NR_landlock_create_ruleset
#define __NR_landlock_create_ruleset 444
#endif
#ifndef __NR_landlock_add_rule
#define __NR_landlock_add_rule 445
#endif
#ifndef __NR_landlock_restrict_self
#define __NR_landlock_restrict_self 446
#endif

#ifndef LANDLOCK_ACCESS_FS_REFER
#define LANDLOCK_ACCESS_FS_REFER (1ULL << 13)
#endif
#ifndef LANDLOCK_ACCESS_FS_TRUNCATE
#define LANDLOCK_ACCESS_FS_TRUNCATE (1ULL << 14)
#endif
#ifndef LANDLOCK_ACCESS_FS_IOCTL_DEV
#define LANDLOCK_ACCESS_FS_IOCTL_DEV (1ULL << 15)
#endif

namespace prism::host::detail {

namespace {

constexpr std::uint64_t kFsAbiV1Mask =
    LANDLOCK_ACCESS_FS_EXECUTE | LANDLOCK_ACCESS_FS_WRITE_FILE | LANDLOCK_ACCESS_FS_READ_FILE |
    LANDLOCK_ACCESS_FS_READ_DIR | LANDLOCK_ACCESS_FS_REMOVE_DIR | LANDLOCK_ACCESS_FS_REMOVE_FILE |
    LANDLOCK_ACCESS_FS_MAKE_CHAR | LANDLOCK_ACCESS_FS_MAKE_DIR | LANDLOCK_ACCESS_FS_MAKE_REG |
    LANDLOCK_ACCESS_FS_MAKE_SOCK | LANDLOCK_ACCESS_FS_MAKE_FIFO | LANDLOCK_ACCESS_FS_MAKE_BLOCK |
    LANDLOCK_ACCESS_FS_MAKE_SYM;

constexpr std::uint64_t kFileValidAccessMask =
    LANDLOCK_ACCESS_FS_EXECUTE | LANDLOCK_ACCESS_FS_WRITE_FILE | LANDLOCK_ACCESS_FS_READ_FILE |
    LANDLOCK_ACCESS_FS_TRUNCATE | LANDLOCK_ACCESS_FS_IOCTL_DEV;

constexpr std::uint64_t kReadExecDirAccess =
    LANDLOCK_ACCESS_FS_READ_FILE | LANDLOCK_ACCESS_FS_READ_DIR | LANDLOCK_ACCESS_FS_EXECUTE;

constexpr std::uint64_t kReadOnlyDirAccess =
    LANDLOCK_ACCESS_FS_READ_FILE | LANDLOCK_ACCESS_FS_READ_DIR;

constexpr std::uint64_t kDeviceDirAccess =
    LANDLOCK_ACCESS_FS_READ_FILE | LANDLOCK_ACCESS_FS_WRITE_FILE | LANDLOCK_ACCESS_FS_READ_DIR |
    LANDLOCK_ACCESS_FS_IOCTL_DEV;

constexpr std::uint64_t kPrivateTmpDirAccess =
    LANDLOCK_ACCESS_FS_READ_FILE | LANDLOCK_ACCESS_FS_WRITE_FILE | LANDLOCK_ACCESS_FS_READ_DIR |
    LANDLOCK_ACCESS_FS_REMOVE_DIR | LANDLOCK_ACCESS_FS_REMOVE_FILE | LANDLOCK_ACCESS_FS_MAKE_DIR |
    LANDLOCK_ACCESS_FS_MAKE_REG | LANDLOCK_ACCESS_FS_MAKE_SYM | LANDLOCK_ACCESS_FS_REFER |
    LANDLOCK_ACCESS_FS_TRUNCATE;

constexpr std::uint64_t kSocketFileAccess =
    LANDLOCK_ACCESS_FS_READ_FILE | LANDLOCK_ACCESS_FS_WRITE_FILE;

int QueryLandlockAbi() noexcept
{
    return static_cast<int>(
        ::syscall(__NR_landlock_create_ruleset, nullptr, 0, LANDLOCK_CREATE_RULESET_VERSION));
}

std::uint64_t SupportedFsAccessMask(int abi) noexcept
{
    std::uint64_t mask = kFsAbiV1Mask;
    if (abi >= 2) {
        mask |= LANDLOCK_ACCESS_FS_REFER;
    }
    if (abi >= 3) {
        mask |= LANDLOCK_ACCESS_FS_TRUNCATE;
    }
    if (abi >= 5) {
        mask |= LANDLOCK_ACCESS_FS_IOCTL_DEV;
    }
    return mask;
}

bool AddPathRule(int ruleset_fd, const std::filesystem::path &path, std::uint64_t access,
                 std::uint64_t handled_fs, bool require_dir, std::string *diagnostic)
{
    if (path.empty()) {
        return true;
    }

    const int flags = O_PATH | O_CLOEXEC | (require_dir ? O_DIRECTORY : 0);
    const int fd = ::open(path.c_str(), flags);
    if (fd < 0) {
        if (errno == ENOENT || errno == ENOTDIR || errno == EACCES) {
            return true;
        }
        if (diagnostic) {
            *diagnostic = "Landlock open('" + path.string() + "') failed: " + std::strerror(errno);
        }
        return false;
    }

    struct stat st{};
    const bool is_dir = (::fstat(fd, &st) == 0 && S_ISDIR(st.st_mode));
    std::uint64_t effective = access & handled_fs;
    if (!is_dir) {
        effective &= kFileValidAccessMask;
    }

    bool ok = true;
    if (effective != 0ULL) {
        landlock_path_beneath_attr attr{};
        attr.allowed_access = effective;
        attr.parent_fd = fd;
        if (::syscall(__NR_landlock_add_rule, ruleset_fd, LANDLOCK_RULE_PATH_BENEATH, &attr, 0) !=
            0) {
            ok = false;
            if (diagnostic) {
                *diagnostic =
                    "Landlock add_rule('" + path.string() + "') failed: " + std::strerror(errno);
            }
        }
    }

    ::close(fd);
    return ok;
}

bool PopulatePrefixRules(int ruleset_fd, const std::filesystem::path &self_exe,
                         std::uint64_t handled_fs, std::string *diagnostic)
{
    if (self_exe.empty() || !self_exe.has_parent_path()) {
        return true;
    }

    const auto prefix = self_exe.parent_path().parent_path();
    if (prefix.empty()) {
        return true;
    }

    if (!AddPathRule(ruleset_fd, prefix / "lib", kReadExecDirAccess, handled_fs, true,
                     diagnostic)) {
        return false;
    }

    for (const char *sub : kPrismAssetSubdirs) {
        if (!AddPathRule(ruleset_fd, prefix / "share/prism" / sub, kReadOnlyDirAccess, handled_fs,
                         true, diagnostic)) {
            return false;
        }
    }

    return true;
}

bool PopulateReadOnlyRuntimeRules(int ruleset_fd, const ProcessSandboxConfig &config,
                                  const std::filesystem::path &self_exe, std::uint64_t handled_fs,
                                  std::string *diagnostic)
{
    for (const char *dir : kSystemExecDirs) {
        if (!AddPathRule(ruleset_fd, dir, kReadExecDirAccess, handled_fs, true, diagnostic)) {
            return false;
        }
    }
    for (const char *dir : kSystemReadOnlyDirs) {
        if (!AddPathRule(ruleset_fd, dir, kReadOnlyDirAccess, handled_fs, true, diagnostic)) {
            return false;
        }
    }
    if (!AddPathRule(ruleset_fd, "/proc/self", kReadOnlyDirAccess, handled_fs, true, diagnostic)) {
        return false;
    }
    for (const char *file : kSystemReadOnlyFiles) {
        if (!AddPathRule(ruleset_fd, file, LANDLOCK_ACCESS_FS_READ_FILE, handled_fs, false,
                         diagnostic)) {
            return false;
        }
    }
    for (const char *file : kProcReadOnlyFiles) {
        if (!AddPathRule(ruleset_fd, file, LANDLOCK_ACCESS_FS_READ_FILE, handled_fs, false,
                         diagnostic)) {
            return false;
        }
    }
    for (const char *env_var : kPrismResourceEnvDirs) {
        if (const char *value = std::getenv(env_var); value && *value) {
            if (!AddPathRule(ruleset_fd, value, kReadOnlyDirAccess, handled_fs, true, diagnostic)) {
                return false;
            }
        }
    }
    if (const char *asset_root = std::getenv("PRISM_ASSET_ROOT"); asset_root && *asset_root) {
        const std::filesystem::path root(asset_root);
        for (const char *sub : kPrismAssetSubdirs) {
            if (!AddPathRule(ruleset_fd, root / sub, kReadOnlyDirAccess, handled_fs, true,
                             diagnostic)) {
                return false;
            }
        }
    }
    if (!ForEachColonPath(std::getenv("LD_LIBRARY_PATH"), [&](const std::filesystem::path &dir) {
            return AddPathRule(ruleset_fd, dir, kReadExecDirAccess, handled_fs, true, diagnostic);
        })) {
        return false;
    }
    if (!PopulatePrefixRules(ruleset_fd, self_exe, handled_fs, diagnostic)) {
        return false;
    }
    if (!AddPathRule(ruleset_fd, config.package_root, kReadExecDirAccess, handled_fs, true,
                     diagnostic)) {
        return false;
    }
    if (config.font_path.empty()) {
        return true;
    }
    return AddPathRule(ruleset_fd, config.font_path, LANDLOCK_ACCESS_FS_READ_FILE, handled_fs,
                       false, diagnostic);
}

bool PopulateSocketAndDeviceRules(int ruleset_fd, const ProcessSandboxConfig &config,
                                  std::uint64_t handled_fs, std::string *diagnostic)
{
    if (!AddPathRule(ruleset_fd, "/dev/dri", kDeviceDirAccess, handled_fs, true, diagnostic)) {
        return false;
    }
    for (const char *dev : kCharDeviceFiles) {
        if (!AddPathRule(ruleset_fd, dev, kSocketFileAccess, handled_fs, false, diagnostic)) {
            return false;
        }
    }
    if (!AddPathRule(ruleset_fd, "/tmp", kPrivateTmpDirAccess, handled_fs, true, diagnostic)) {
        return false;
    }
    if (!AddPathRule(ruleset_fd, config.wayland_socket, kSocketFileAccess, handled_fs, false,
                     diagnostic)) {
        return false;
    }
    if (!AddPathRule(ruleset_fd, config.prismd_socket, kSocketFileAccess, handled_fs, false,
                     diagnostic)) {
        return false;
    }
    return AddPathRule(ruleset_fd, config.inspect_dir, LANDLOCK_ACCESS_FS_REMOVE_FILE, handled_fs,
                       true, diagnostic);
}

} // namespace

bool ApplyOptionalLandlock(const ProcessSandboxConfig &config,
                           const std::filesystem::path &self_exe, SandboxStatus *status,
                           std::string *diagnostic)
{
    const int abi = QueryLandlockAbi();
    if (abi < 0) {
        const int err = errno;
        if (err == ENOSYS || err == EOPNOTSUPP) {
            if (status) {
                status->landlock_active = false;
                status->landlock_abi = 0;
            }
            return true;
        }
        if (diagnostic) {
            *diagnostic = "Landlock ABI query failed: " + std::string(std::strerror(err));
        }
        return false;
    }

    const std::uint64_t handled_fs = SupportedFsAccessMask(abi);
    landlock_ruleset_attr attr{};
    attr.handled_access_fs = handled_fs;

    const int ruleset_fd =
        static_cast<int>(::syscall(__NR_landlock_create_ruleset, &attr, sizeof(attr), 0));
    if (ruleset_fd < 0) {
        if (diagnostic) {
            *diagnostic = "Landlock create_ruleset failed: " + std::string(std::strerror(errno));
        }
        return false;
    }

    const bool rules_ok =
        PopulateReadOnlyRuntimeRules(ruleset_fd, config, self_exe, handled_fs, diagnostic) &&
        PopulateSocketAndDeviceRules(ruleset_fd, config, handled_fs, diagnostic);

    bool restricted = false;
    if (rules_ok) {
        if (::syscall(__NR_landlock_restrict_self, ruleset_fd, 0) == 0) {
            restricted = true;
        } else if (diagnostic) {
            *diagnostic = "Landlock restrict_self failed: " + std::string(std::strerror(errno));
        }
    }

    ::close(ruleset_fd);
    if (restricted && status) {
        status->landlock_active = true;
        status->landlock_abi = abi;
    }
    return restricted;
}

} // namespace prism::host::detail
