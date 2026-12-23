#include "dock_models.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <unordered_set>
#include <utility>

namespace prism::dock {

namespace {

struct DefaultPinsDto {
    std::vector<std::string> pinned_apps;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(DefaultPinsDto, pinned_apps)

std::string ToLower(std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    for (unsigned char ch : s) {
        out.push_back(static_cast<char>(std::tolower(ch)));
    }
    return out;
}

bool ContainsCaseInsensitive(std::string_view haystack, std::string_view needle)
{
    if (needle.empty()) {
        return true;
    }
    return ToLower(haystack).find(ToLower(needle)) != std::string::npos;
}

void SortShellItems(std::vector<proto::shell::ShellItem> &items)
{
    std::sort(items.begin(), items.end(),
              [](const proto::shell::ShellItem &a, const proto::shell::ShellItem &b) {
                  if (a.order != b.order) {
                      return a.order < b.order;
                  }
                  return a.item_id < b.item_id;
              });
}

} // namespace

std::uint8_t DockCatalogModel::AccentKindFor(std::string_view accent) noexcept
{
    if (accent == "rose") {
        return 1;
    }
    if (accent == "cyan") {
        return 2;
    }
    if (accent == "ice" || accent == "blue") {
        return 3;
    }
    if (accent == "emerald" || accent == "green") {
        return 4;
    }
    if (accent == "violet" || accent == "purple") {
        return 5;
    }
    return 0;
}

void DockCatalogModel::LoadDefaultPins(const std::filesystem::path &pins_file)
{
    std::ifstream in(pins_file);
    if (!in.is_open()) {
        return;
    }

    const auto parsed = nlohmann::json::parse(in, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
        return;
    }

    try {
        const auto dto = parsed.get<DefaultPinsDto>();
        if (!dto.pinned_apps.empty()) {
            SetPinnedApps(dto.pinned_apps);
        }
    } catch (...) {
    }
}

void DockCatalogModel::SetPinnedApps(std::vector<std::string> app_ids)
{
    pinned_order_.clear();
    std::unordered_set<std::string> seen;
    for (auto &id : app_ids) {
        if (!id.empty() && seen.insert(id).second) {
            pinned_order_.push_back(std::move(id));
        }
    }
}

void DockCatalogModel::SetInstalledApps(const std::vector<proto::apps::InstalledApp> &apps)
{
    installed_.clear();
    for (const auto &app : apps) {
        if (!app.app_id.empty()) {
            installed_.insert_or_assign(app.app_id, app);
        }
    }
}

void DockCatalogModel::ClearRunningInstances()
{
    running_instances_.clear();
}

void DockCatalogModel::UpsertRunningInstance(std::uint64_t instance_id, std::string app_id)
{
    if (!app_id.empty()) {
        running_instances_[instance_id] = std::move(app_id);
    }
}

void DockCatalogModel::RemoveRunningInstance(std::uint64_t instance_id)
{
    running_instances_.erase(instance_id);
}

void DockCatalogModel::SetLaunching(std::string_view app_id, bool launching)
{
    if (launching) {
        launching_[std::string(app_id)] = true;
    } else {
        launching_.erase(std::string(app_id));
    }
}

bool DockCatalogModel::TogglePin(std::string_view app_id)
{
    const auto it = std::find(pinned_order_.begin(), pinned_order_.end(), app_id);
    if (it != pinned_order_.end()) {
        pinned_order_.erase(it);
        return false;
    }
    pinned_order_.emplace_back(app_id);
    return true;
}

bool DockCatalogModel::IsRunning(std::string_view app_id) const
{
    for (const auto &[id, running_app] : running_instances_) {
        (void)id;
        if (running_app == app_id) {
            return true;
        }
    }
    return false;
}

bool DockCatalogModel::IsPinned(std::string_view app_id) const
{
    return std::find(pinned_order_.begin(), pinned_order_.end(), app_id) != pinned_order_.end();
}

ResolvedAppInfo DockCatalogModel::ResolveOne(std::string_view app_id) const
{
    ResolvedAppInfo out;
    out.app_id = std::string(app_id);
    out.name = std::string(app_id);
    out.icon = "layers";
    out.running = IsRunning(app_id);
    out.pinned = IsPinned(app_id);
    if (const auto lit = launching_.find(out.app_id); lit != launching_.end()) {
        out.launching = lit->second;
    }

    if (const auto it = installed_.find(out.app_id); it != installed_.end()) {
        if (!it->second.name.empty()) {
            out.name = it->second.name;
        }
        if (!it->second.icon.empty()) {
            out.icon = it->second.icon;
        }
        out.accent_kind = AccentKindFor(it->second.accent);
    }
    return out;
}

std::vector<ResolvedAppInfo> DockCatalogModel::BuildPinnedBar() const
{
    std::vector<ResolvedAppInfo> out;
    out.reserve(pinned_order_.size());
    for (const auto &app_id : pinned_order_) {
        if (const auto it = installed_.find(app_id); it != installed_.end() && it->second.hidden) {
            continue;
        }
        out.push_back(ResolveOne(app_id));
    }
    return out;
}

std::vector<ResolvedAppInfo> DockCatalogModel::BuildUnpinnedRunningBar() const
{
    std::vector<ResolvedAppInfo> out;
    std::unordered_set<std::string> seen;
    for (const auto &[instance_id, app_id] : running_instances_) {
        (void)instance_id;
        if (app_id.empty() || IsPinned(app_id) || !seen.insert(app_id).second) {
            continue;
        }
        if (const auto it = installed_.find(app_id); it != installed_.end() && it->second.hidden) {
            continue;
        }
        out.push_back(ResolveOne(app_id));
    }
    return out;
}

std::vector<ResolvedAppInfo> DockCatalogModel::FilterCatalog(std::string_view query) const
{
    std::vector<ResolvedAppInfo> out;
    for (const auto &[app_id, app] : installed_) {
        if (app.hidden) {
            continue;
        }
        if (!ContainsCaseInsensitive(app.name, query) && !ContainsCaseInsensitive(app_id, query)) {
            continue;
        }
        out.push_back(ResolveOne(app_id));
    }
    std::sort(out.begin(), out.end(), [](const ResolvedAppInfo &a, const ResolvedAppInfo &b) {
        return a.name != b.name ? a.name < b.name : a.app_id < b.app_id;
    });
    return out;
}

std::size_t DockCatalogModel::VisibleCatalogCount() const noexcept
{
    std::size_t count = 0U;
    for (const auto &[id, app] : installed_) {
        (void)id;
        if (!app.hidden) {
            ++count;
        }
    }
    return count;
}

void DockShellModel::ResetItems(const std::vector<proto::shell::ShellItem> &items)
{
    items_.clear();
    for (const auto &item : items) {
        items_.insert_or_assign(item.item_id, item);
    }
}

bool DockShellModel::ApplySlotEvent(const proto::shell::SlotEvent &event)
{
    if (event.kind == proto::shell::SlotEventKind::Removed) {
        return items_.erase(event.item_id) > 0U;
    }
    if (event.kind == proto::shell::SlotEventKind::Upserted) {
        items_.insert_or_assign(event.item_id, event.item);
        return true;
    }
    return false;
}

std::vector<proto::shell::ShellItem> DockShellModel::LeftPluginItems() const
{
    std::vector<proto::shell::ShellItem> out;
    for (const auto &[id, item] : items_) {
        (void)id;
        if (item.slot == proto::shell::Slot::DockLeft && item.visible) {
            out.push_back(item);
        }
    }
    SortShellItems(out);
    return out;
}

std::vector<proto::shell::ShellItem> DockShellModel::RightMatrixItems() const
{
    std::vector<proto::shell::ShellItem> out;
    for (const auto &[id, item] : items_) {
        (void)id;
        if (item.slot == proto::shell::Slot::DockRight && item.visible && !item.standalone) {
            out.push_back(item);
        }
    }
    SortShellItems(out);
    return out;
}

MatrixPageSlice DockShellModel::BuildMatrixPage(std::size_t requested_page) const
{
    MatrixPageSlice slice;
    const auto all = RightMatrixItems();
    if (all.empty()) {
        return slice;
    }

    slice.page_count = (all.size() + kMatrixPageSize - 1U) / kMatrixPageSize;
    slice.page_index = std::min(requested_page, slice.page_count - 1U);

    const std::size_t begin = slice.page_index * kMatrixPageSize;
    const std::size_t end = std::min(all.size(), begin + kMatrixPageSize);
    const std::size_t page_len = end - begin;
    // Distribute evenly across 2 rows (up to 4 columns per row).
    const std::size_t cols =
        std::min<std::size_t>(4U, std::max<std::size_t>(1U, (page_len + 1U) / 2U));

    for (std::size_t i = 0; i < page_len; ++i) {
        if (i < cols) {
            slice.row0.push_back(all[begin + i]);
        } else {
            slice.row1.push_back(all[begin + i]);
        }
    }

    for (std::size_t i = 0; i < all.size(); ++i) {
        const std::size_t p = i / kMatrixPageSize;
        if (p == slice.page_index) {
            continue;
        }
        if (all[i].attention || all[i].badge_count > 0U) {
            slice.has_folded_attention = true;
            slice.attention_page = p;
            break;
        }
    }
    return slice;
}

std::vector<proto::shell::ShellItem> DockShellModel::RightStandaloneItems() const
{
    std::vector<proto::shell::ShellItem> out;
    for (const auto &[id, item] : items_) {
        (void)id;
        if (item.slot == proto::shell::Slot::DockRight && item.visible && item.standalone) {
            out.push_back(item);
        }
    }
    SortShellItems(out);
    return out;
}

const proto::shell::ShellItem *DockShellModel::FindItem(std::string_view item_id) const noexcept
{
    const auto it = items_.find(std::string(item_id));
    return it == items_.end() ? nullptr : &it->second;
}

std::vector<AiActionSpec> DockShellModel::BuildAiActions(std::string_view query)
{
    const std::vector<AiActionSpec> all = {
        {"ai_open_settings", "settings", "Telemetry", "", ""},
        {"ai_open_notes", "document", "Notes", "", ""},
        {"ai_open_music", "music", "Music", "", ""},
        {"ai_toggle_dnd", "moon", "Focus", "", ""},
    };

    std::vector<AiActionSpec> out;
    for (const auto &item : all) {
        if (ContainsCaseInsensitive(item.title, query)) {
            out.push_back(item);
        }
    }
    return out;
}

} // namespace prism::dock
