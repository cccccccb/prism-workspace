#include "sidebar_providers.hpp"

#include "picker_helpers.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <fstream>
#include <set>
#include <sys/inotify.h>
#include <unistd.h>
#include <unordered_map>

namespace prism::file_picker {

namespace {

constexpr std::uint32_t kConfigWatchMask =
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

std::unordered_map<std::string, std::filesystem::path>
ParseUserDirsFile(const std::filesystem::path &config_home, const std::filesystem::path &home_dir)
{
    std::unordered_map<std::string, std::filesystem::path> parsed;
    std::ifstream in(config_home / "user-dirs.dirs");
    if (!in) {
        return parsed;
    }

    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line.front() == '#') {
            continue;
        }
        const std::size_t eq = line.find('=');
        if (eq == std::string::npos || eq + 2U >= line.size()) {
            continue;
        }

        const std::string key = line.substr(0, eq);
        std::string val = line.substr(eq + 1U);
        if (val.size() >= 2U && val.front() == '"' && val.back() == '"') {
            val = val.substr(1U, val.size() - 2U);
        }
        if (val.starts_with("$HOME/")) {
            parsed[key] = home_dir / val.substr(6U);
        } else if (val == "$HOME") {
            parsed[key] = home_dir;
        } else if (!val.empty() && val.front() == '/') {
            parsed[key] = std::filesystem::path(val);
        }
    }
    return parsed;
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

// --- SidebarRegistry ---

void SidebarRegistry::RegisterProvider(std::unique_ptr<ISidebarProvider> provider)
{
    if (provider) {
        providers_.push_back(std::move(provider));
    }
}

void SidebarRegistry::RefreshAll()
{
    for (auto &provider : providers_) {
        provider->Refresh();
    }
}

bool SidebarRegistry::HandleWatchEvents(std::span<const pollfd> ready_fds)
{
    bool any_changed = false;
    for (auto &provider : providers_) {
        if (provider->ConsumeWatchEvents(ready_fds)) {
            any_changed = true;
        }
    }
    return any_changed;
}

void SidebarRegistry::CollectWatchFds(std::vector<pollfd> &out) const
{
    for (const auto &provider : providers_) {
        provider->CollectWatchFds(out);
    }
}

std::vector<SidebarEntry> SidebarRegistry::CollectBySection(SidebarSection section) const
{
    std::vector<SidebarEntry> out;
    std::int64_t next_id = static_cast<std::int64_t>(section) * 1000 + 1;

    for (const auto &provider : providers_) {
        if (provider->Section() != section) {
            continue;
        }
        auto items = provider->CollectEntries();
        for (auto &item : items) {
            item.section = section;
            item.id = next_id++;
            out.push_back(std::move(item));
        }
    }
    return out;
}

std::filesystem::path
SidebarRegistry::ResolveInitialDirectory(std::string_view token, std::string_view resolved_last,
                                         const std::filesystem::path &home_dir) const
{
    std::error_code ec;
    if (!resolved_last.empty() && std::filesystem::is_directory(resolved_last, ec)) {
        return CanonicalOrSelf(resolved_last);
    }

    const std::string lower = ToLowerAscii(token);
    if (!lower.empty() && lower != "last") {
        for (const auto &provider : providers_) {
            const auto resolved = provider->ResolveToken(lower);
            if (!resolved.empty() && std::filesystem::is_directory(resolved, ec)) {
                return CanonicalOrSelf(resolved);
            }
        }
    }

    return home_dir;
}

ISidebarProvider *SidebarRegistry::FindProvider(std::string_view id) noexcept
{
    for (auto &provider : providers_) {
        if (provider->Id() == id) {
            return provider.get();
        }
    }
    return nullptr;
}

const ISidebarProvider *SidebarRegistry::FindProvider(std::string_view id) const noexcept
{
    for (const auto &provider : providers_) {
        if (provider->Id() == id) {
            return provider.get();
        }
    }
    return nullptr;
}

// --- SystemPlacesProvider ---

SystemPlacesProvider::SystemPlacesProvider(std::filesystem::path home_dir,
                                           std::vector<XdgPlaceRuleDto> rules)
    : home_dir_(CanonicalOrSelf(home_dir)), config_home_(ResolveXdgConfigHome(home_dir_)),
      rules_(std::move(rules))
{
    SetupWatch();
    Refresh();
}

SystemPlacesProvider::~SystemPlacesProvider()
{
    if (inotify_fd_ >= 0) {
        ::close(inotify_fd_);
    }
}

void SystemPlacesProvider::SetupWatch()
{
    std::error_code ec;
    if (!std::filesystem::is_directory(config_home_, ec)) {
        return;
    }
    inotify_fd_ = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (inotify_fd_ >= 0) {
        ::inotify_add_watch(inotify_fd_, config_home_.c_str(), kConfigWatchMask);
    }
}

void SystemPlacesProvider::Refresh()
{
    const auto user_dirs = ParseUserDirsFile(config_home_, home_dir_);
    std::vector<SidebarEntry> next;
    std::set<std::filesystem::path> seen;

    for (const auto &rule : rules_) {
        std::filesystem::path candidate;
        if (rule.xdg_key == "HOME") {
            candidate = home_dir_;
        } else if (const auto it = user_dirs.find(rule.xdg_key); it != user_dirs.end()) {
            candidate = it->second;
        } else if (!rule.fallback_subpath.empty()) {
            candidate = home_dir_ / rule.fallback_subpath;
        } else {
            continue;
        }

        std::error_code ec;
        if (!std::filesystem::is_directory(candidate, ec)) {
            continue;
        }
        const auto canon = CanonicalOrSelf(candidate);
        if (!seen.insert(canon).second) {
            continue;
        }

        SidebarEntry entry;
        entry.section = SidebarSection::Places;
        entry.provider_id = std::string(kSystemPlacesProviderId);
        entry.token = ToLowerAscii(rule.token);
        entry.label = rule.label.empty() ? canon.filename().string() : rule.label;
        entry.icon_name = rule.icon.empty() ? std::string("folder") : rule.icon;
        entry.path = canon;
        next.push_back(std::move(entry));
    }

    entries_ = std::move(next);
}

std::vector<SidebarEntry> SystemPlacesProvider::CollectEntries() const
{
    return entries_;
}

void SystemPlacesProvider::CollectWatchFds(std::vector<pollfd> &out) const
{
    if (inotify_fd_ >= 0) {
        out.push_back({inotify_fd_, POLLIN, 0});
    }
}

bool SystemPlacesProvider::ConsumeWatchEvents(std::span<const pollfd> ready_fds)
{
    if (!HasReadyEvent(ready_fds, inotify_fd_, POLLIN)) {
        return false;
    }
    if (!DrainInotify(inotify_fd_)) {
        return false;
    }

    const auto prev = entries_;
    Refresh();
    return !EntriesEquivalent(prev, entries_);
}

std::filesystem::path SystemPlacesProvider::ResolveToken(std::string_view token) const
{
    const std::string lower = ToLowerAscii(token);
    for (const auto &entry : entries_) {
        if (entry.token == lower) {
            return entry.path;
        }
    }
    return {};
}

// --- UserBookmarksProvider ---

UserBookmarksProvider::UserBookmarksProvider(std::filesystem::path home_dir,
                                             BookmarksPolicyDto policy)
    : home_dir_(CanonicalOrSelf(home_dir)),
      prism_bookmarks_path_(ResolvePrismBookmarksPath(home_dir_)),
      gtk_bookmarks_path_(ResolveGtkBookmarksPath(home_dir_)), policy_(std::move(policy))
{
    SetupWatches();
    Refresh();
}

UserBookmarksProvider::~UserBookmarksProvider()
{
    if (inotify_fd_ >= 0) {
        ::close(inotify_fd_);
    }
}

void UserBookmarksProvider::SetupWatches()
{
    inotify_fd_ = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (inotify_fd_ < 0) {
        return;
    }

    std::error_code ec;
    const auto cfg_home = ResolveXdgConfigHome(home_dir_);
    if (std::filesystem::is_directory(cfg_home, ec)) {
        ::inotify_add_watch(inotify_fd_, cfg_home.c_str(), IN_CREATE | IN_MOVED_TO);
    }
    RefreshWatchesIfNeeded();
}

void UserBookmarksProvider::RefreshWatchesIfNeeded()
{
    if (inotify_fd_ < 0) {
        return;
    }
    std::error_code ec;
    const auto prism_dir = prism_bookmarks_path_.parent_path();
    if (!watching_prism_dir_ && std::filesystem::is_directory(prism_dir, ec)) {
        watching_prism_dir_ =
            (::inotify_add_watch(inotify_fd_, prism_dir.c_str(), kConfigWatchMask) >= 0);
    }
    const auto gtk_dir = gtk_bookmarks_path_.parent_path();
    if (!watching_gtk_dir_ && policy_.import_gtk_bookmarks &&
        std::filesystem::is_directory(gtk_dir, ec)) {
        watching_gtk_dir_ =
            (::inotify_add_watch(inotify_fd_, gtk_dir.c_str(), kConfigWatchMask) >= 0);
    }
}

void UserBookmarksProvider::Refresh()
{
    RefreshWatchesIfNeeded();
    stored_prism_ = LoadPrismBookmarks(prism_bookmarks_path_);

    const std::string default_icon =
        policy_.default_icon.empty() ? std::string("folder") : policy_.default_icon;
    const std::size_t limit = std::clamp<std::size_t>(policy_.max_items, 1U, 128U);

    std::vector<SidebarEntry> next;
    std::set<std::filesystem::path> seen;

    auto append_item = [&](const BookmarkEntryDto &dto, bool removable) {
        if (next.size() >= limit || dto.path.empty()) {
            return;
        }
        std::error_code ec;
        if (!std::filesystem::is_directory(dto.path, ec)) {
            return;
        }
        const auto canon = CanonicalOrSelf(dto.path);
        if (!seen.insert(canon).second) {
            return;
        }

        SidebarEntry entry;
        entry.section = SidebarSection::Pinned;
        entry.provider_id = std::string(kUserBookmarksProviderId);
        entry.label = dto.label.empty()
                          ? (canon.filename().empty() ? canon.string() : canon.filename().string())
                          : dto.label;
        entry.icon_name = dto.icon.empty() ? default_icon : dto.icon;
        entry.path = canon;
        entry.removable = removable;
        next.push_back(std::move(entry));
    };

    for (const auto &item : stored_prism_) {
        append_item(item, true);
    }
    if (policy_.import_gtk_bookmarks) {
        const auto gtk_items = LoadGtkBookmarksReadOnly(gtk_bookmarks_path_);
        for (const auto &item : gtk_items) {
            append_item(item, false);
        }
    }

    entries_ = std::move(next);
}

std::vector<SidebarEntry> UserBookmarksProvider::CollectEntries() const
{
    return entries_;
}

void UserBookmarksProvider::CollectWatchFds(std::vector<pollfd> &out) const
{
    if (inotify_fd_ >= 0) {
        out.push_back({inotify_fd_, POLLIN, 0});
    }
}

bool UserBookmarksProvider::ConsumeWatchEvents(std::span<const pollfd> ready_fds)
{
    if (!HasReadyEvent(ready_fds, inotify_fd_, POLLIN)) {
        return false;
    }
    if (!DrainInotify(inotify_fd_)) {
        return false;
    }

    const auto prev = entries_;
    Refresh();
    return !EntriesEquivalent(prev, entries_);
}

bool UserBookmarksProvider::IsPinned(const std::filesystem::path &dir) const
{
    const auto canon = CanonicalOrSelf(dir);
    return std::any_of(stored_prism_.begin(), stored_prism_.end(),
                       [&canon](const auto &item) { return CanonicalOrSelf(item.path) == canon; });
}

bool UserBookmarksProvider::PinDirectory(const std::filesystem::path &dir,
                                         std::string_view custom_label)
{
    std::error_code ec;
    if (dir.empty() || !std::filesystem::is_directory(dir, ec)) {
        return false;
    }

    const auto canon = CanonicalOrSelf(dir);
    if (IsPinned(canon)) {
        return true;
    }

    const std::size_t limit = std::clamp<std::size_t>(policy_.max_items, 1U, 128U);
    if (stored_prism_.size() >= limit) {
        return false;
    }

    BookmarkEntryDto item;
    item.path = canon.string();
    item.label = custom_label.empty()
                     ? (canon.filename().empty() ? canon.string() : canon.filename().string())
                     : std::string(custom_label);
    item.icon = policy_.default_icon.empty() ? std::string("folder") : policy_.default_icon;
    stored_prism_.push_back(std::move(item));

    if (!SavePrismBookmarks(prism_bookmarks_path_, stored_prism_)) {
        stored_prism_.pop_back();
        return false;
    }

    Refresh();
    return true;
}

bool UserBookmarksProvider::UnpinDirectory(const std::filesystem::path &dir)
{
    const auto canon = CanonicalOrSelf(dir);
    const auto prev_size = stored_prism_.size();
    stored_prism_.erase(std::remove_if(stored_prism_.begin(), stored_prism_.end(),
                                       [&canon](const BookmarkEntryDto &item) {
                                           return CanonicalOrSelf(item.path) == canon;
                                       }),
                        stored_prism_.end());
    if (stored_prism_.size() == prev_size) {
        return false;
    }

    SavePrismBookmarks(prism_bookmarks_path_, stored_prism_);
    Refresh();
    return true;
}

void RegisterDefaultSidebarProviders(SidebarRegistry &registry,
                                     const std::filesystem::path &home_dir,
                                     const SidebarConfigDto &config)
{
    registry.RegisterProvider(std::make_unique<SystemPlacesProvider>(home_dir, config.xdg_places));
    registry.RegisterProvider(std::make_unique<UserBookmarksProvider>(home_dir, config.bookmarks));
    registry.RegisterProvider(std::make_unique<KernelMountDeviceProvider>(config.mount_policy));
}

} // namespace prism::file_picker
