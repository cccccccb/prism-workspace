#pragma once

#include "sidebar_config.hpp"
#include "sidebar_provider.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace prism::file_picker {

constexpr std::string_view kSystemPlacesProviderId = "system.xdg_places";
constexpr std::string_view kUserBookmarksProviderId = "user.bookmarks";
constexpr std::string_view kKernelMountsProviderId = "kernel.mounts";

class SystemPlacesProvider final : public ISidebarProvider {
public:
    SystemPlacesProvider(std::filesystem::path home_dir, std::vector<XdgPlaceRuleDto> rules);
    ~SystemPlacesProvider() override;

    std::string_view Id() const noexcept override
    {
        return kSystemPlacesProviderId;
    }

    SidebarSection Section() const noexcept override
    {
        return SidebarSection::Places;
    }

    void Refresh() override;
    std::vector<SidebarEntry> CollectEntries() const override;
    void CollectWatchFds(std::vector<pollfd> &out) const override;
    bool ConsumeWatchEvents(std::span<const pollfd> ready_fds) override;
    std::filesystem::path ResolveToken(std::string_view token) const override;

private:
    void SetupWatch();

    std::filesystem::path home_dir_;
    std::filesystem::path config_home_;
    std::vector<XdgPlaceRuleDto> rules_;
    std::vector<SidebarEntry> entries_;
    int inotify_fd_{-1};
};

class UserBookmarksProvider final : public ISidebarProvider {
public:
    UserBookmarksProvider(std::filesystem::path home_dir, BookmarksPolicyDto policy);
    ~UserBookmarksProvider() override;

    std::string_view Id() const noexcept override
    {
        return kUserBookmarksProviderId;
    }

    SidebarSection Section() const noexcept override
    {
        return SidebarSection::Pinned;
    }

    void Refresh() override;
    std::vector<SidebarEntry> CollectEntries() const override;
    void CollectWatchFds(std::vector<pollfd> &out) const override;
    bool ConsumeWatchEvents(std::span<const pollfd> ready_fds) override;

    bool IsPinned(const std::filesystem::path &dir) const;
    bool PinDirectory(const std::filesystem::path &dir, std::string_view custom_label = {});
    bool UnpinDirectory(const std::filesystem::path &dir);

private:
    void SetupWatches();
    void RefreshWatchesIfNeeded();

    std::filesystem::path home_dir_;
    std::filesystem::path prism_bookmarks_path_;
    std::filesystem::path gtk_bookmarks_path_;
    BookmarksPolicyDto policy_;
    std::vector<BookmarkEntryDto> stored_prism_;
    std::vector<SidebarEntry> entries_;
    int inotify_fd_{-1};
    bool watching_prism_dir_{false};
    bool watching_gtk_dir_{false};
};

class KernelMountDeviceProvider final : public ISidebarProvider {
public:
    explicit KernelMountDeviceProvider(MountPolicyDto policy);
    ~KernelMountDeviceProvider() override;

    std::string_view Id() const noexcept override
    {
        return kKernelMountsProviderId;
    }

    SidebarSection Section() const noexcept override
    {
        return SidebarSection::Devices;
    }

    void Refresh() override;
    std::vector<SidebarEntry> CollectEntries() const override;
    void CollectWatchFds(std::vector<pollfd> &out) const override;
    bool ConsumeWatchEvents(std::span<const pollfd> ready_fds) override;

private:
    void SetupWatch();
    std::string ReadMountinfoRaw() const;

    MountPolicyDto policy_;
    std::vector<SidebarEntry> entries_;
    bool use_proc_pollpri_{false};
    int mountinfo_fd_{-1};
    int inotify_fd_{-1};
};

void RegisterDefaultSidebarProviders(SidebarRegistry &registry,
                                     const std::filesystem::path &home_dir,
                                     const SidebarConfigDto &config);

} // namespace prism::file_picker
