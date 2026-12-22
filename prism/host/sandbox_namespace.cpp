#include "process_sandbox_p.hpp"

#include <array>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sched.h>
#include <span>
#include <string_view>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace prism::host::detail {

namespace {

constexpr std::array<std::pair<unsigned long, unsigned long>, 6> kVfsToMountFlags = {{
    {ST_NOSUID, MS_NOSUID},
    {ST_NODEV, MS_NODEV},
    {ST_NOEXEC, MS_NOEXEC},
    {ST_NOATIME, MS_NOATIME},
    {ST_NODIRATIME, MS_NODIRATIME},
    {ST_RELATIME, MS_RELATIME},
}};

void SetDiagnostic(std::string *diagnostic, std::string message)
{
    if (diagnostic) {
        *diagnostic = std::move(message);
    }
}

bool WriteProcFile(const char *path, std::string_view content, bool ignore_enoent,
                   std::string *diagnostic)
{
    const int fd = ::open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) {
        if (ignore_enoent && errno == ENOENT) {
            return true;
        }
        SetDiagnostic(diagnostic,
                      std::string("open('") + path + "') failed: " + std::strerror(errno));
        return false;
    }

    const ssize_t written = ::write(fd, content.data(), content.size());
    const int write_errno = errno;
    ::close(fd);
    if (written != static_cast<ssize_t>(content.size())) {
        SetDiagnostic(diagnostic,
                      std::string("write('") + path + "') failed: " + std::strerror(write_errno));
        return false;
    }

    return true;
}

bool EnterUserAndMountNamespaces(uid_t uid, gid_t gid, bool allow_network, std::string *diagnostic)
{
    const int flags =
        CLONE_NEWUSER | CLONE_NEWNS | CLONE_NEWIPC | (allow_network ? 0 : CLONE_NEWNET);
    if (::unshare(flags) != 0) {
        SetDiagnostic(diagnostic, std::string("unshare(USER|NS|IPC") +
                                      (allow_network ? "" : "|NET") +
                                      ") failed: " + std::strerror(errno));
        return false;
    }

    if (!WriteProcFile("/proc/self/setgroups", "deny\n", /*ignore_enoent=*/true, diagnostic)) {
        return false;
    }

    const std::string uid_map = std::to_string(uid) + " " + std::to_string(uid) + " 1\n";
    const std::string gid_map = std::to_string(gid) + " " + std::to_string(gid) + " 1\n";
    if (!WriteProcFile("/proc/self/uid_map", uid_map, /*ignore_enoent=*/false, diagnostic) ||
        !WriteProcFile("/proc/self/gid_map", gid_map, /*ignore_enoent=*/false, diagnostic)) {
        return false;
    }

    if (::mount(nullptr, "/", nullptr, MS_REC | MS_PRIVATE, nullptr) != 0) {
        SetDiagnostic(diagnostic, std::string("mount(MS_PRIVATE) failed: ") + std::strerror(errno));
        return false;
    }

    return true;
}

class StageDirGuard {
public:
    StageDirGuard() = default;

    explicit StageDirGuard(std::filesystem::path path) : path_(std::move(path))
    {
    }

    ~StageDirGuard()
    {
        if (!path_.empty()) {
            (void)::umount2(path_.c_str(), MNT_DETACH);
            (void)::rmdir(path_.c_str());
        }
    }

    StageDirGuard(const StageDirGuard &) = delete;
    StageDirGuard &operator=(const StageDirGuard &) = delete;

    void Release() noexcept
    {
        path_.clear();
    }

private:
    std::filesystem::path path_;
};

bool CreateStageRoot(std::filesystem::path *out_stage, std::string *diagnostic)
{
    std::filesystem::path base("/tmp");
    if (const char *runtime_dir = std::getenv("XDG_RUNTIME_DIR"); runtime_dir && *runtime_dir) {
        struct stat st{};
        if (::stat(runtime_dir, &st) == 0 && S_ISDIR(st.st_mode)) {
            base = runtime_dir;
        }
    }

    std::string tmpl = (base / "prism-jail-XXXXXX").string();
    std::vector<char> buf(tmpl.begin(), tmpl.end());
    buf.push_back('\0');
    if (!::mkdtemp(buf.data())) {
        SetDiagnostic(diagnostic,
                      std::string("mkdtemp('") + tmpl + "') failed: " + std::strerror(errno));
        return false;
    }

    const std::filesystem::path stage(buf.data());
    if (::mount("tmpfs", stage.c_str(), "tmpfs", MS_NOSUID | MS_NODEV, "size=16m,mode=0755") != 0) {
        const int err = errno;
        (void)::rmdir(stage.c_str());
        SetDiagnostic(diagnostic, std::string("mount(stage tmpfs) failed: ") + std::strerror(err));
        return false;
    }

    *out_stage = stage;
    return true;
}

bool EnsureDirPath(const std::filesystem::path &path, mode_t mode, std::string *diagnostic)
{
    std::error_code ec;
    std::filesystem::create_directories(path, ec);
    if (ec) {
        SetDiagnostic(diagnostic,
                      "create_directories('" + path.string() + "') failed: " + ec.message());
        return false;
    }

    (void)::chmod(path.c_str(), mode);
    return true;
}

bool IsCoveredByMountedDir(const std::filesystem::path &normalized,
                           std::span<const std::filesystem::path> mounted_dirs)
{
    for (const auto &root : mounted_dirs) {
        auto root_it = root.begin();
        auto path_it = normalized.begin();
        while (root_it != root.end() && path_it != normalized.end() && *root_it == *path_it) {
            ++root_it;
            ++path_it;
        }
        if (root_it == root.end()) {
            return true;
        }
    }

    return false;
}

std::filesystem::path StageDestination(const std::filesystem::path &stage,
                                       const std::filesystem::path &abs_path)
{
    return stage / abs_path.relative_path();
}

bool RemountReadOnly(const std::filesystem::path &target, std::string *diagnostic)
{
    struct statvfs vfs{};
    if (::statvfs(target.c_str(), &vfs) != 0) {
        SetDiagnostic(diagnostic,
                      "statvfs('" + target.string() + "') failed: " + std::strerror(errno));
        return false;
    }

    unsigned long preserved = 0;
    for (const auto &[vfs_bit, mount_bit] : kVfsToMountFlags) {
        if ((vfs.f_flag & vfs_bit) != 0) {
            preserved |= mount_bit;
        }
    }

    const unsigned long flags = MS_REMOUNT | MS_BIND | MS_RDONLY | preserved;
    if (::mount(nullptr, target.c_str(), nullptr, flags, nullptr) != 0) {
        SetDiagnostic(diagnostic, "mount(MS_REMOUNT|MS_RDONLY, '" + target.string() +
                                      "') failed: " + std::strerror(errno));
        return false;
    }

    return true;
}

bool RecreateSymlink(const std::filesystem::path &src, const std::filesystem::path &dest,
                     std::string *diagnostic)
{
    std::array<char, 4096> link_target{};
    const ssize_t len = ::readlink(src.c_str(), link_target.data(), link_target.size() - 1U);
    if (len < 0) {
        SetDiagnostic(diagnostic,
                      "readlink('" + src.string() + "') failed: " + std::strerror(errno));
        return false;
    }

    link_target[static_cast<std::size_t>(len)] = '\0';
    if (!EnsureDirPath(dest.parent_path(), 0755, diagnostic)) {
        return false;
    }
    if (::symlink(link_target.data(), dest.c_str()) != 0 && errno != EEXIST) {
        SetDiagnostic(diagnostic,
                      "symlink('" + dest.string() + "') failed: " + std::strerror(errno));
        return false;
    }

    return true;
}

bool BindMountDir(const std::filesystem::path &stage, const std::filesystem::path &raw_src,
                  bool read_only, bool recreate_symlink,
                  std::vector<std::filesystem::path> &mounted_ro, std::string *diagnostic)
{
    if (raw_src.empty() || !raw_src.is_absolute()) {
        return true;
    }

    const std::filesystem::path src = raw_src.lexically_normal();
    if (read_only && IsCoveredByMountedDir(src, mounted_ro)) {
        return true;
    }

    const std::filesystem::path dest = StageDestination(stage, src);
    if (recreate_symlink) {
        struct stat lst{};
        if (::lstat(src.c_str(), &lst) != 0) {
            if (errno == ENOENT || errno == ENOTDIR || errno == EACCES) {
                return true;
            }
            SetDiagnostic(diagnostic,
                          "lstat('" + src.string() + "') failed: " + std::strerror(errno));
            return false;
        }
        if (S_ISLNK(lst.st_mode)) {
            return RecreateSymlink(src, dest, diagnostic);
        }
    }

    struct stat st{};
    if (::stat(src.c_str(), &st) != 0) {
        if (errno == ENOENT || errno == ENOTDIR || errno == EACCES) {
            return true;
        }
        SetDiagnostic(diagnostic, "stat('" + src.string() + "') failed: " + std::strerror(errno));
        return false;
    }
    if (!S_ISDIR(st.st_mode)) {
        return true;
    }

    if (!EnsureDirPath(dest, 0755, diagnostic)) {
        return false;
    }

    if (::mount(src.c_str(), dest.c_str(), nullptr, MS_BIND | MS_REC, nullptr) != 0) {
        SetDiagnostic(diagnostic,
                      "mount(MS_BIND, '" + src.string() + "') failed: " + std::strerror(errno));
        return false;
    }

    if (read_only) {
        if (!RemountReadOnly(dest, diagnostic)) {
            return false;
        }
        mounted_ro.push_back(src);
    }

    return true;
}

bool BindMountFile(const std::filesystem::path &stage, const std::filesystem::path &raw_src,
                   bool read_only, std::span<const std::filesystem::path> mounted_ro,
                   std::string *diagnostic)
{
    if (raw_src.empty() || !raw_src.is_absolute()) {
        return true;
    }

    const std::filesystem::path src = raw_src.lexically_normal();
    if (read_only && IsCoveredByMountedDir(src, mounted_ro)) {
        return true;
    }

    struct stat st{};
    if (::stat(src.c_str(), &st) != 0) {
        if (errno == ENOENT || errno == ENOTDIR || errno == EACCES) {
            return true;
        }
        SetDiagnostic(diagnostic, "stat('" + src.string() + "') failed: " + std::strerror(errno));
        return false;
    }
    if (S_ISDIR(st.st_mode)) {
        return true;
    }

    const std::filesystem::path dest = StageDestination(stage, src);
    if (!EnsureDirPath(dest.parent_path(), 0755, diagnostic)) {
        return false;
    }

    const int fd = ::open(dest.c_str(), O_CREAT | O_WRONLY | O_CLOEXEC, 0600);
    if (fd < 0) {
        SetDiagnostic(diagnostic, "create placeholder('" + dest.string() +
                                      "') failed: " + std::strerror(errno));
        return false;
    }
    ::close(fd);

    if (::mount(src.c_str(), dest.c_str(), nullptr, MS_BIND, nullptr) != 0) {
        SetDiagnostic(diagnostic, "mount(MS_BIND file, '" + src.string() +
                                      "') failed: " + std::strerror(errno));
        return false;
    }

    if (read_only && !RemountReadOnly(dest, diagnostic)) {
        return false;
    }

    return true;
}

bool MountLdLibraryPaths(const std::filesystem::path &stage,
                         std::vector<std::filesystem::path> &mounted_ro, std::string *diagnostic)
{
    return ForEachColonPath(std::getenv("LD_LIBRARY_PATH"), [&](const std::filesystem::path &dir) {
        return BindMountDir(stage, dir, /*read_only=*/true, /*recreate_symlink=*/false, mounted_ro,
                            diagnostic);
    });
}

bool MountPrismRuntimePaths(const std::filesystem::path &stage,
                            const std::filesystem::path &self_exe,
                            std::vector<std::filesystem::path> &mounted_ro, std::string *diagnostic)
{
    if (!MountLdLibraryPaths(stage, mounted_ro, diagnostic)) {
        return false;
    }

    if (!self_exe.empty() && self_exe.has_parent_path()) {
        const std::filesystem::path prefix = self_exe.parent_path().parent_path();
        if (!prefix.empty()) {
            if (!BindMountDir(stage, prefix / "lib", /*read_only=*/true, /*recreate_symlink=*/false,
                              mounted_ro, diagnostic)) {
                return false;
            }
            for (const char *sub : kPrismAssetSubdirs) {
                if (!BindMountDir(stage, prefix / "share/prism" / sub, /*read_only=*/true,
                                  /*recreate_symlink=*/false, mounted_ro, diagnostic)) {
                    return false;
                }
            }
        }
    }

    for (const char *env_var : kPrismResourceEnvDirs) {
        if (const char *value = std::getenv(env_var); value && *value) {
            if (!BindMountDir(stage, value, /*read_only=*/true, /*recreate_symlink=*/false,
                              mounted_ro, diagnostic)) {
                return false;
            }
        }
    }

    if (const char *asset_root = std::getenv("PRISM_ASSET_ROOT"); asset_root && *asset_root) {
        const std::filesystem::path root(asset_root);
        for (const char *sub : kPrismAssetSubdirs) {
            if (!BindMountDir(stage, root / sub, /*read_only=*/true, /*recreate_symlink=*/false,
                              mounted_ro, diagnostic)) {
                return false;
            }
        }
    }

    return true;
}

bool MountSystemAndAppPaths(const std::filesystem::path &stage, const ProcessSandboxConfig &config,
                            const std::filesystem::path &self_exe,
                            std::vector<std::filesystem::path> &mounted_ro, std::string *diagnostic)
{
    for (const char *dir : kSystemExecDirs) {
        if (!BindMountDir(stage, dir, /*read_only=*/true, /*recreate_symlink=*/true, mounted_ro,
                          diagnostic)) {
            return false;
        }
    }

    for (const char *dir : kSystemReadOnlyDirs) {
        if (!BindMountDir(stage, dir, /*read_only=*/true, /*recreate_symlink=*/false, mounted_ro,
                          diagnostic)) {
            return false;
        }
    }

    for (const char *file : kSystemReadOnlyFiles) {
        if (!BindMountFile(stage, file, /*read_only=*/true, mounted_ro, diagnostic)) {
            return false;
        }
    }

    if (!MountPrismRuntimePaths(stage, self_exe, mounted_ro, diagnostic)) {
        return false;
    }

    if (!BindMountDir(stage, config.package_root, /*read_only=*/true, /*recreate_symlink=*/false,
                      mounted_ro, diagnostic)) {
        return false;
    }

    return BindMountFile(stage, config.font_path, /*read_only=*/true, mounted_ro, diagnostic);
}

bool MountMinimalDevAndProc(const std::filesystem::path &stage, pid_t self_pid,
                            std::vector<std::filesystem::path> &mounted_ro, std::string *diagnostic)
{
    if (!BindMountDir(stage, "/dev/dri", /*read_only=*/false, /*recreate_symlink=*/false,
                      mounted_ro, diagnostic)) {
        return false;
    }

    for (const char *dev : kCharDeviceFiles) {
        if (!BindMountFile(stage, dev, /*read_only=*/false, mounted_ro, diagnostic)) {
            return false;
        }
    }

    const std::string pid_text = std::to_string(self_pid);
    const std::filesystem::path self_proc = std::filesystem::path("/proc") / pid_text;
    if (!BindMountDir(stage, self_proc, /*read_only=*/false, /*recreate_symlink=*/false, mounted_ro,
                      diagnostic)) {
        return false;
    }

    const std::filesystem::path proc_self_link = stage / "proc/self";
    if (::symlink(pid_text.c_str(), proc_self_link.c_str()) != 0 && errno != EEXIST) {
        SetDiagnostic(diagnostic,
                      std::string("symlink('/proc/self') failed: ") + std::strerror(errno));
        return false;
    }

    for (const char *file : kProcReadOnlyFiles) {
        if (!BindMountFile(stage, file, /*read_only=*/true, mounted_ro, diagnostic)) {
            return false;
        }
    }

    return true;
}

bool MountPrivateTmp(const std::filesystem::path &stage, std::string *diagnostic)
{
    const std::filesystem::path tmp_dest = stage / "tmp";
    if (!EnsureDirPath(tmp_dest, 0777, diagnostic)) {
        return false;
    }

    if (::mount("tmpfs", tmp_dest.c_str(), "tmpfs", MS_NOSUID | MS_NODEV, "size=64m,mode=1777") !=
        0) {
        SetDiagnostic(diagnostic,
                      std::string("mount(private /tmp) failed: ") + std::strerror(errno));
        return false;
    }

    return true;
}

bool MountRuntimeSockets(const std::filesystem::path &stage, const ProcessSandboxConfig &config,
                         std::vector<std::filesystem::path> &mounted_ro, std::string *diagnostic)
{
    if (const char *runtime_dir = std::getenv("XDG_RUNTIME_DIR"); runtime_dir && *runtime_dir) {
        const std::filesystem::path rt(runtime_dir);
        if (rt.is_absolute() && !EnsureDirPath(StageDestination(stage, rt), 0700, diagnostic)) {
            return false;
        }
    }

    if (!BindMountFile(stage, config.wayland_socket, /*read_only=*/false, mounted_ro, diagnostic)) {
        return false;
    }
    if (!BindMountFile(stage, config.prismd_socket, /*read_only=*/false, mounted_ro, diagnostic)) {
        return false;
    }

    return BindMountDir(stage, config.inspect_dir, /*read_only=*/false, /*recreate_symlink=*/false,
                        mounted_ro, diagnostic);
}

bool PivotIntoStageRoot(const std::filesystem::path &stage, std::string *diagnostic)
{
    const std::filesystem::path oldroot = stage / "oldroot";
    if (!EnsureDirPath(oldroot, 0700, diagnostic)) {
        return false;
    }

    if (::chdir(stage.c_str()) != 0) {
        SetDiagnostic(diagnostic, std::string("chdir(stage) failed: ") + std::strerror(errno));
        return false;
    }

    if (::syscall(SYS_pivot_root, ".", "oldroot") != 0) {
        SetDiagnostic(diagnostic, std::string("pivot_root failed: ") + std::strerror(errno));
        return false;
    }

    if (::chdir("/") != 0) {
        SetDiagnostic(diagnostic, std::string("chdir('/') failed: ") + std::strerror(errno));
        return false;
    }

    // Remove the empty host staging directory before detaching oldroot so zero temp dirs leak.
    const std::filesystem::path old_stage =
        std::filesystem::path("/oldroot") / stage.relative_path();
    (void)::rmdir(old_stage.c_str());

    if (::umount2("/oldroot", MNT_DETACH) != 0) {
        SetDiagnostic(diagnostic,
                      std::string("umount2('/oldroot') failed: ") + std::strerror(errno));
        return false;
    }
    (void)::rmdir("/oldroot");

    if (::mount(nullptr, "/", nullptr, MS_REMOUNT | MS_RDONLY | MS_NOSUID | MS_NODEV, nullptr) !=
        0) {
        SetDiagnostic(diagnostic,
                      std::string("mount(remount / RO) failed: ") + std::strerror(errno));
        return false;
    }

    return true;
}

} // namespace

bool ApplyNamespaceJail(const ProcessSandboxConfig &config, const std::filesystem::path &self_exe,
                        SandboxStatus *status, std::string *diagnostic)
{
    const uid_t uid = ::getuid();
    const gid_t gid = ::getgid();
    const pid_t self_pid = ::getpid();

    if (!EnterUserAndMountNamespaces(uid, gid, config.allow_network, diagnostic)) {
        return false;
    }

    std::filesystem::path stage;
    if (!CreateStageRoot(&stage, diagnostic)) {
        return false;
    }
    StageDirGuard stage_guard(stage);

    std::vector<std::filesystem::path> mounted_ro;
    if (!MountPrivateTmp(stage, diagnostic) ||
        !MountSystemAndAppPaths(stage, config, self_exe, mounted_ro, diagnostic) ||
        !MountMinimalDevAndProc(stage, self_pid, mounted_ro, diagnostic) ||
        !MountRuntimeSockets(stage, config, mounted_ro, diagnostic) ||
        !PivotIntoStageRoot(stage, diagnostic)) {
        return false;
    }

    stage_guard.Release();
    if (status) {
        status->namespace_active = true;
        status->net_isolated = !config.allow_network;
    }
    return true;
}

} // namespace prism::host::detail
