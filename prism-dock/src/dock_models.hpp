#pragma once

#include "prism/protocols/apps.hpp"
#include "prism/protocols/shell.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace prism::dock {

struct ResolvedAppInfo {
    std::string app_id;
    std::string name;
    std::string icon;
    std::uint8_t accent_kind{0};
    bool running{false};
    bool pinned{false};
    bool launching{false};
};

struct AiActionSpec {
    std::string action_id;
    std::string icon;
    std::string title;
    std::string subtitle;
    std::string badge;
};

class DockCatalogModel {
public:
    void LoadDefaultPins(const std::filesystem::path &pins_file);
    void SetPinnedApps(std::vector<std::string> app_ids);

    const std::vector<std::string> &PinnedApps() const noexcept
    {
        return pinned_order_;
    }

    void SetInstalledApps(const std::vector<proto::apps::InstalledApp> &apps);
    void ClearRunningInstances();
    void UpsertRunningInstance(std::uint64_t instance_id, std::string app_id);
    void RemoveRunningInstance(std::uint64_t instance_id);
    void SetLaunching(std::string_view app_id, bool launching);

    bool TogglePin(std::string_view app_id);

    std::vector<ResolvedAppInfo> BuildPinnedBar() const;
    std::vector<ResolvedAppInfo> BuildUnpinnedRunningBar() const;
    std::vector<ResolvedAppInfo> FilterCatalog(std::string_view query) const;
    std::size_t VisibleCatalogCount() const noexcept;

    static std::uint8_t AccentKindFor(std::string_view accent) noexcept;

private:
    bool IsRunning(std::string_view app_id) const;
    bool IsPinned(std::string_view app_id) const;
    ResolvedAppInfo ResolveOne(std::string_view app_id) const;

    std::vector<std::string> pinned_order_;
    std::unordered_map<std::string, proto::apps::InstalledApp> installed_;
    std::map<std::uint64_t, std::string> running_instances_;
    std::unordered_map<std::string, bool> launching_;
};

struct MatrixPageSlice {
    std::vector<proto::shell::ShellItem> row0;
    std::vector<proto::shell::ShellItem> row1;
    std::size_t page_index{0};
    std::size_t page_count{1};
    bool has_folded_attention{false};
    std::size_t attention_page{0};
};

class DockShellModel {
public:
    static constexpr std::size_t kMatrixPageSize = 8U;
    static constexpr std::uint32_t kDockSlotMask =
        (1U << static_cast<std::uint32_t>(proto::shell::Slot::DockLeft)) |
        (1U << static_cast<std::uint32_t>(proto::shell::Slot::DockRight));

    void ResetItems(const std::vector<proto::shell::ShellItem> &items);
    bool ApplySlotEvent(const proto::shell::SlotEvent &event);

    std::vector<proto::shell::ShellItem> LeftPluginItems() const;
    std::vector<proto::shell::ShellItem> RightMatrixItems() const;
    MatrixPageSlice BuildMatrixPage(std::size_t requested_page) const;
    std::vector<proto::shell::ShellItem> RightStandaloneItems() const;
    const proto::shell::ShellItem *FindItem(std::string_view item_id) const noexcept;

    static std::vector<AiActionSpec> BuildAiActions(std::string_view query);

private:
    std::unordered_map<std::string, proto::shell::ShellItem> items_;
};

} // namespace prism::dock
