#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <poll.h>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace prism::file_picker {

enum class SidebarSection : std::uint8_t {
    Places = 0,
    Pinned = 1,
    Devices = 2,
};

struct SidebarEntry {
    std::int64_t id{0};
    SidebarSection section{SidebarSection::Places};
    std::string provider_id;
    std::string token;
    std::string label;
    std::string icon_name;
    std::filesystem::path path;
    bool removable{false};
    bool active{false};
};

class ISidebarProvider {
public:
    virtual ~ISidebarProvider() = default;

    virtual std::string_view Id() const noexcept = 0;
    virtual SidebarSection Section() const noexcept = 0;

    virtual void Refresh() = 0;
    virtual std::vector<SidebarEntry> CollectEntries() const = 0;

    virtual void CollectWatchFds(std::vector<pollfd> &out) const
    {
        (void)out;
    }

    virtual bool ConsumeWatchEvents(std::span<const pollfd> ready_fds)
    {
        (void)ready_fds;
        return false;
    }

    virtual std::filesystem::path ResolveToken(std::string_view token) const
    {
        (void)token;
        return {};
    }
};

class SidebarRegistry {
public:
    SidebarRegistry() = default;
    ~SidebarRegistry() = default;

    SidebarRegistry(const SidebarRegistry &) = delete;
    SidebarRegistry &operator=(const SidebarRegistry &) = delete;

    void RegisterProvider(std::unique_ptr<ISidebarProvider> provider);

    void RefreshAll();
    bool HandleWatchEvents(std::span<const pollfd> ready_fds);
    void CollectWatchFds(std::vector<pollfd> &out) const;

    std::vector<SidebarEntry> CollectBySection(SidebarSection section) const;
    std::filesystem::path ResolveInitialDirectory(std::string_view token,
                                                  std::string_view resolved_last,
                                                  const std::filesystem::path &home_dir) const;

    ISidebarProvider *FindProvider(std::string_view id) noexcept;
    const ISidebarProvider *FindProvider(std::string_view id) const noexcept;

private:
    std::vector<std::unique_ptr<ISidebarProvider>> providers_;
};

} // namespace prism::file_picker
