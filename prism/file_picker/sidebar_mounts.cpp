#include "sidebar_providers.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <fcntl.h>
#include <fstream>
#include <set>
#include <sstream>
#include <sys/inotify.h>
#include <unistd.h>
#include <unordered_map>

namespace prism::file_picker {

namespace {

constexpr std::uint32_t kMountWatchMask =
    IN_CLOSE_WRITE | IN_MOVED_TO | IN_MOVED_FROM | IN_CREATE | IN_DELETE | IN_ATTRIB;

bool HasReadyEvent(std::span<const pollfd> ready_fds, int fd, short mask) noexcept
{
    if (fd < 0) {
        return false;
    }
    for (const auto &pfd : ready_fds) {
        if (pfd.fd == fd && (pfd.revents & mask) != 0) {
            return true;
        }
    }
    return false;
}

bool DrainInotify(int fd) noexcept
{
    if (fd < 0) {
        return false;
    }
    alignas(inotify_event) std::array<char, 2048> buf{};
    bool drained = false;
    while (true) {
        const ssize_t n = ::read(fd, buf.data(), buf.size());
        if (n > 0) {
            drained = true;
            continue;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        break;
    }
    return drained;
}

std::filesystem::path CanonicalOrSelf(const std::filesystem::path &path)
{
    std::error_code ec;
    const auto canon = std::filesystem::weakly_canonical(path, ec);
    return ec ? path : canon;
}

std::string UnescapeMountField(std::string_view raw)
{
    std::string out;
    out.reserve(raw.size());
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\\' && i + 3U < raw.size() && raw[i + 1U] >= '0' && raw[i + 1U] <= '7' &&
            raw[i + 2U] >= '0' && raw[i + 2U] <= '7' && raw[i + 3U] >= '0' && raw[i + 3U] <= '7') {
            const int code =
                ((raw[i + 1U] - '0') << 6) | ((raw[i + 2U] - '0') << 3) | (raw[i + 3U] - '0');
            out.push_back(static_cast<char>(code));
            i += 3U;
            continue;
        }
        out.push_back(raw[i]);
    }
    return out;
}

struct ParsedMountLine {
    std::string mount_point;
    std::string fs_type;
    std::string mount_source;
};

bool ParseMountinfoLine(const std::string &line, ParsedMountLine &out)
{
    std::istringstream iss(line);
    std::string mount_id;
    std::string parent_id;
    std::string major_minor;
    std::string root;
    std::string mount_point;
    std::string mount_options;
    if (!(iss >> mount_id >> parent_id >> major_minor >> root >> mount_point >> mount_options)) {
        return false;
    }

    std::string token;
    bool found_sep = false;
    while (iss >> token) {
        if (token == "-") {
            found_sep = true;
            break;
        }
    }
    if (!found_sep) {
        return false;
    }

    std::string fs_type;
    std::string mount_source;
    if (!(iss >> fs_type >> mount_source)) {
        return false;
    }

    out.mount_point = UnescapeMountField(mount_point);
    out.fs_type = UnescapeMountField(fs_type);
    out.mount_source = UnescapeMountField(mount_source);
    return !out.mount_point.empty() && !out.fs_type.empty();
}

bool ContainsString(const std::vector<std::string> &list, std::string_view value) noexcept
{
    return std::any_of(list.begin(), list.end(),
                       [value](const std::string &item) { return item == value; });
}

bool MatchesExcludedPrefix(std::string_view mount_point,
                           const std::vector<std::string> &prefixes) noexcept
{
    for (const auto &prefix : prefixes) {
        if (prefix.empty()) {
            continue;
        }
        if (mount_point == prefix) {
            return true;
        }
        if (mount_point.starts_with(prefix) && mount_point.size() > prefix.size() &&
            (prefix.back() == '/' || mount_point[prefix.size()] == '/')) {
            return true;
        }
    }
    return false;
}

std::unordered_map<std::string, std::string> BuildDeviceLabelMap(const std::string &by_label_dir)
{
    std::unordered_map<std::string, std::string> labels;
    std::error_code ec;
    if (by_label_dir.empty() || !std::filesystem::is_directory(by_label_dir, ec)) {
        return labels;
    }

    for (const auto &entry : std::filesystem::directory_iterator(by_label_dir, ec)) {
        std::error_code item_ec;
        const auto dev = std::filesystem::canonical(entry.path(), item_ec);
        if (!item_ec && !dev.empty()) {
            labels.emplace(dev.string(), entry.path().filename().string());
        }
    }
    return labels;
}

std::string DeriveMountLabel(const ParsedMountLine &mount,
                             const std::unordered_map<std::string, std::string> &dev_labels)
{
    if (!dev_labels.empty() && !mount.mount_source.empty() && mount.mount_source.front() == '/') {
        const auto canon_dev = CanonicalOrSelf(mount.mount_source).string();
        if (const auto it = dev_labels.find(canon_dev); it != dev_labels.end()) {
            return it->second;
        }
    }

    if (mount.fs_type == "9p" && mount.mount_source.size() >= 2U &&
        std::isalpha(static_cast<unsigned char>(mount.mount_source[0])) &&
        mount.mount_source[1] == ':') {
        return std::string(1U, static_cast<char>(std::toupper(
                                   static_cast<unsigned char>(mount.mount_source[0])))) +
               ":";
    }

    const std::filesystem::path mp(mount.mount_point);
    const std::string base = mp.filename().string();
    return base.empty() ? mount.mount_point : base;
}

bool EntriesEquivalent(const std::vector<SidebarEntry> &a, const std::vector<SidebarEntry> &b)
{
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].label != b[i].label || a[i].path != b[i].path ||
            a[i].icon_name != b[i].icon_name || a[i].removable != b[i].removable) {
            return false;
        }
    }
    return true;
}

} // namespace

KernelMountDeviceProvider::KernelMountDeviceProvider(MountPolicyDto policy)
    : policy_(std::move(policy))
{
    SetupWatch();
    Refresh();
}

KernelMountDeviceProvider::~KernelMountDeviceProvider()
{
    if (mountinfo_fd_ >= 0) {
        ::close(mountinfo_fd_);
    }
    if (inotify_fd_ >= 0) {
        ::close(inotify_fd_);
    }
}

void KernelMountDeviceProvider::SetupWatch()
{
    if (policy_.mountinfo_path.empty()) {
        return;
    }

    if (policy_.mountinfo_path.starts_with("/proc/")) {
        mountinfo_fd_ = ::open(policy_.mountinfo_path.c_str(), O_RDONLY | O_CLOEXEC);
        use_proc_pollpri_ = (mountinfo_fd_ >= 0);
        return;
    }

    const std::filesystem::path parent =
        std::filesystem::path(policy_.mountinfo_path).parent_path();
    std::error_code ec;
    if (!parent.empty() && std::filesystem::is_directory(parent, ec)) {
        inotify_fd_ = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
        if (inotify_fd_ >= 0) {
            ::inotify_add_watch(inotify_fd_, parent.c_str(), kMountWatchMask);
        }
    }
}

std::string KernelMountDeviceProvider::ReadMountinfoRaw() const
{
    if (use_proc_pollpri_ && mountinfo_fd_ >= 0) {
        if (::lseek(mountinfo_fd_, 0, SEEK_SET) < 0) {
            return {};
        }
        std::string content;
        std::array<char, 4096> buf{};
        while (true) {
            const ssize_t n = ::read(mountinfo_fd_, buf.data(), buf.size());
            if (n > 0) {
                content.append(buf.data(), static_cast<std::size_t>(n));
                continue;
            }
            if (n < 0 && errno == EINTR) {
                continue;
            }
            break;
        }
        return content;
    }

    std::ifstream in(policy_.mountinfo_path);
    if (!in) {
        return {};
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

void KernelMountDeviceProvider::Refresh()
{
    const std::string raw = ReadMountinfoRaw();
    if (raw.empty()) {
        entries_.clear();
        return;
    }

    const auto dev_labels = BuildDeviceLabelMap(policy_.by_label_dir);
    const std::string default_icon =
        policy_.default_icon.empty() ? std::string("memory") : policy_.default_icon;
    const std::string network_icon =
        policy_.network_icon.empty() ? default_icon : policy_.network_icon;
    const std::size_t limit = std::clamp<std::size_t>(policy_.max_devices, 1U, 64U);

    std::vector<SidebarEntry> next;
    std::set<std::filesystem::path> seen_paths;

    std::istringstream stream(raw);
    std::string line;
    while (std::getline(stream, line)) {
        if (next.size() >= limit) {
            break;
        }

        ParsedMountLine parsed;
        if (!ParseMountinfoLine(line, parsed)) {
            continue;
        }
        if (parsed.mount_point == "/" && !policy_.include_root) {
            continue;
        }
        if (!policy_.allowed_fstypes.empty() &&
            !ContainsString(policy_.allowed_fstypes, parsed.fs_type)) {
            continue;
        }
        if (MatchesExcludedPrefix(parsed.mount_point, policy_.excluded_mount_prefixes)) {
            continue;
        }

        std::error_code ec;
        if (!std::filesystem::is_directory(parsed.mount_point, ec)) {
            continue;
        }
        const auto canon = CanonicalOrSelf(parsed.mount_point);
        if (!seen_paths.insert(canon).second) {
            continue;
        }

        const bool is_net = ContainsString(policy_.network_fstypes, parsed.fs_type);

        SidebarEntry entry;
        entry.section = SidebarSection::Devices;
        entry.provider_id = std::string(kKernelMountsProviderId);
        entry.label = DeriveMountLabel(parsed, dev_labels);
        entry.icon_name = is_net ? network_icon : default_icon;
        entry.path = canon;
        next.push_back(std::move(entry));
    }

    entries_ = std::move(next);
}

std::vector<SidebarEntry> KernelMountDeviceProvider::CollectEntries() const
{
    return entries_;
}

void KernelMountDeviceProvider::CollectWatchFds(std::vector<pollfd> &out) const
{
    if (use_proc_pollpri_ && mountinfo_fd_ >= 0) {
        out.push_back({mountinfo_fd_, static_cast<short>(POLLPRI | POLLERR), 0});
    }
    if (inotify_fd_ >= 0) {
        out.push_back({inotify_fd_, POLLIN, 0});
    }
}

bool KernelMountDeviceProvider::ConsumeWatchEvents(std::span<const pollfd> ready_fds)
{
    bool triggered = false;
    if (use_proc_pollpri_ && HasReadyEvent(ready_fds, mountinfo_fd_, POLLPRI | POLLERR)) {
        triggered = true;
    }
    if (HasReadyEvent(ready_fds, inotify_fd_, POLLIN) && DrainInotify(inotify_fd_)) {
        triggered = true;
    }
    if (!triggered) {
        return false;
    }

    const auto prev = entries_;
    Refresh();
    return !EntriesEquivalent(prev, entries_);
}

} // namespace prism::file_picker
