#pragma once

#include "desktop_contract.hpp"
#include "overview_model.hpp"

#include "prism/protocols/dialog.hpp"
#include "prism/protocols/presets.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace prism::desktop {

enum class PresetFilter : std::uint8_t {
    All = 0,
    Pinned = 1,
    Ai = 2,
};

PresetFilter ParsePresetFilter(std::string_view token) noexcept;
std::string_view PresetFilterToken(PresetFilter filter) noexcept;

struct OwnedPresetCard {
    std::string id;
    std::string name;
    std::string category;
    std::string icon;
    bool pinned{false};
    bool ai_recommended{false};
    bool read_only{false};
    bool is_open{false};
    std::string open_workspace;
    double sort_rank{0.0};
    std::vector<PresetSlotBox> slots;

    PresetBlueprintCard AsView() const noexcept
    {
        PresetBlueprintCard out{};
        out.id = id;
        out.name = name;
        out.category = category;
        out.icon = icon;
        out.pinned = pinned;
        out.ai_recommended = ai_recommended;
        out.read_only = read_only;
        out.is_open = is_open;
        out.open_workspace = open_workspace;
        out.sort_rank = sort_rank;
        out.slots = slots;
        return out;
    }
};

class DesktopPresetsStore {
public:
    static constexpr std::size_t kOverviewPageSize = 5U;

    void SetPresets(std::vector<proto::presets::WorkspacePreset> presets);

    const proto::presets::WorkspacePreset *FindById(std::string_view preset_id) const noexcept;
    std::string FormatWorkspaceLabel(std::string_view workspace_name,
                                     std::string_view preset_id) const;

    std::vector<OwnedPresetCard> BuildCards(const OverviewSnapshotData &overview) const;
    std::size_t FilteredPageCount(PresetFilter filter, std::string_view query) const;

    proto::dialog::Show BuildSaveDialogRequest(std::string_view workspace_name,
                                               std::string_view parent_window) const;
    proto::presets::Save BuildSaveRequest(std::string_view raw_name, bool pinned,
                                          std::vector<proto::presets::PresetNode> nodes) const;

private:
    std::string AllocateUniqueId(std::string_view raw_name) const;

    std::vector<proto::presets::WorkspacePreset> presets_;
};

} // namespace prism::desktop
