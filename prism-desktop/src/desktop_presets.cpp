#include "desktop_presets.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <unordered_map>

namespace prism::desktop {

PresetFilter ParsePresetFilter(std::string_view token) noexcept
{
    static constexpr std::array<std::pair<std::string_view, PresetFilter>, 3> kTable = {{
        {"all", PresetFilter::All},
        {"pinned", PresetFilter::Pinned},
        {"ai", PresetFilter::Ai},
    }};
    for (const auto &[name, value] : kTable) {
        if (name == token) {
            return value;
        }
    }
    return PresetFilter::All;
}

std::string_view PresetFilterToken(PresetFilter filter) noexcept
{
    switch (filter) {
    case PresetFilter::All:
        return "all";
    case PresetFilter::Pinned:
        return "pinned";
    case PresetFilter::Ai:
        return "ai";
    }
    return "all";
}

namespace {

constexpr double kSlotAreaX = 8.0;
constexpr double kSlotAreaY = 28.0;
constexpr double kSlotAreaW = 132.0;
constexpr double kSlotAreaH = 50.0;
constexpr double kSlotGap = 3.0;

std::string Trim(std::string_view s)
{
    std::size_t begin = 0U;
    while (begin < s.size() && std::isspace(static_cast<unsigned char>(s[begin]))) {
        ++begin;
    }
    std::size_t end = s.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(s[end - 1U]))) {
        --end;
    }
    return std::string(s.substr(begin, end - begin));
}

bool ContainsCi(std::string_view haystack, std::string_view needle)
{
    if (needle.empty()) {
        return true;
    }
    std::string h;
    h.reserve(haystack.size());
    for (unsigned char c : haystack) {
        h.push_back(static_cast<char>(std::tolower(c)));
    }
    std::string n;
    n.reserve(needle.size());
    for (unsigned char c : needle) {
        n.push_back(static_cast<char>(std::tolower(c)));
    }
    return h.find(n) != std::string::npos;
}

std::string SlugifyPresetId(std::string_view name)
{
    std::string slug;
    slug.reserve(std::min<std::size_t>(name.size(), 48U));
    bool prev_sep = false;
    for (unsigned char ch : name) {
        if (std::isalnum(ch)) {
            slug.push_back(static_cast<char>(std::tolower(ch)));
            prev_sep = false;
        } else if (!slug.empty() && !prev_sep) {
            slug.push_back('_');
            prev_sep = true;
        }
        if (slug.size() >= 48U) {
            break;
        }
    }
    while (!slug.empty() && slug.back() == '_') {
        slug.pop_back();
    }
    if (slug.empty()) {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::system_clock::now().time_since_epoch())
                            .count();
        slug = "ws_" + std::to_string(ms);
    }
    return slug;
}

} // namespace

void DesktopPresetsStore::SetPresets(std::vector<proto::presets::WorkspacePreset> presets)
{
    presets_ = std::move(presets);
}

const proto::presets::WorkspacePreset *
DesktopPresetsStore::FindById(std::string_view preset_id) const noexcept
{
    for (const auto &preset : presets_) {
        if (preset.id == preset_id) {
            return &preset;
        }
    }
    return nullptr;
}

std::string DesktopPresetsStore::FormatWorkspaceLabel(std::string_view workspace_name,
                                                      std::string_view preset_id) const
{
    if (!preset_id.empty()) {
        if (const auto *preset = FindById(preset_id); preset && !preset->name.empty()) {
            return std::string(workspace_name) + " \xC2\xB7 " + preset->name;
        }
    }
    return "Workspace " + std::string(workspace_name);
}

std::vector<OwnedPresetCard>
DesktopPresetsStore::BuildCards(const OverviewSnapshotData &overview,
                                const prism::app::AppVisualResolver &app_visuals) const
{
    std::unordered_map<std::string, std::string> open_by_preset;
    for (const auto &ws : overview.workspaces) {
        if (!ws.preset_id.empty()) {
            open_by_preset.emplace(ws.preset_id, ws.name);
        }
    }

    std::vector<OwnedPresetCard> cards;
    cards.reserve(presets_.size());
    for (std::size_t i = 0; i < presets_.size(); ++i) {
        const auto &src = presets_[i];
        OwnedPresetCard card;
        card.id = src.id;
        card.name = src.name.empty() ? src.id : src.name;
        card.category = src.category;
        card.icon = src.icon.empty() ? "layout-bsp" : src.icon;
        card.pinned = src.pinned;
        card.ai_recommended = src.ai_recommended;
        card.read_only = src.read_only;

        if (const auto it = open_by_preset.find(src.id); it != open_by_preset.end()) {
            card.is_open = true;
            card.open_workspace = it->second;
        }

        if (src.ai_recommended) {
            card.sort_rank = static_cast<double>(i);
        } else if (src.pinned) {
            card.sort_rank = 1000.0 + static_cast<double>(src.pin_order);
        } else {
            card.sort_rank = 10000.0 + static_cast<double>(i);
        }

        card.owned_slots.reserve(src.slots.size());
        for (std::size_t s = 0; s < src.slots.size(); ++s) {
            const auto &slot = src.slots[s];
            OwnedPresetSlotBox box{};
            box.idx = static_cast<double>(s);
            box.x = std::round(kSlotAreaX + slot.x * kSlotAreaW + kSlotGap * 0.5);
            box.y = std::round(kSlotAreaY + slot.y * kSlotAreaH + kSlotGap * 0.5);
            box.w = std::max(8.0, std::round(slot.w * kSlotAreaW - kSlotGap));
            box.h = std::max(8.0, std::round(slot.h * kSlotAreaH - kSlotGap));
            const auto visual = app_visuals.Resolve(slot.app_id);
            const auto icon_spec =
                prism::app::ComputeSlotIconSpec(box.w, box.h, 0.46, 10.0, 20.0, 14.0);
            box.icon = visual.icon;
            box.has_icon = icon_spec.visible && !box.icon.empty();
            box.icon_size = icon_spec.icon_size;
            box.accent_kind = static_cast<double>(visual.accent_kind);
            card.owned_slots.push_back(std::move(box));
        }

        cards.push_back(std::move(card));
    }
    return cards;
}

std::size_t DesktopPresetsStore::FilteredPageCount(PresetFilter filter,
                                                   std::string_view query) const
{
    std::size_t matched = 0U;
    for (const auto &preset : presets_) {
        bool pass_filter = false;
        switch (filter) {
        case PresetFilter::All:
            pass_filter = true;
            break;
        case PresetFilter::Pinned:
            pass_filter = preset.pinned;
            break;
        case PresetFilter::Ai:
            pass_filter = preset.ai_recommended;
            break;
        }
        if (!pass_filter) {
            continue;
        }
        const std::string_view display =
            preset.name.empty() ? std::string_view(preset.id) : std::string_view(preset.name);
        if (!ContainsCi(display, query)) {
            continue;
        }
        ++matched;
    }
    return std::max<std::size_t>(1U, (matched + kOverviewPageSize - 1U) / kOverviewPageSize);
}

proto::dialog::Show
DesktopPresetsStore::BuildSaveDialogRequest(std::string_view workspace_name,
                                            std::string_view parent_window) const
{
    proto::dialog::Show req;
    req.parent_window.assign(parent_window);
    req.tone = proto::dialog::Tone::Info;
    req.icon = "layout-bsp";
    req.title = "Save Workspace";
    req.dismiss_on_escape = true;

    proto::dialog::DialogField name_field;
    name_field.id = "name";
    name_field.label = "Name";
    name_field.kind = proto::dialog::FieldKind::Text;
    name_field.placeholder = "Workspace preset name";
    name_field.initial_value = "Workspace " + std::string(workspace_name);
    name_field.required = true;
    req.fields.push_back(std::move(name_field));

    proto::dialog::DialogField pin_field;
    pin_field.id = "pin";
    pin_field.label = "Pin to Dock";
    pin_field.kind = proto::dialog::FieldKind::Checkbox;
    pin_field.checked = true;
    req.fields.push_back(std::move(pin_field));

    proto::dialog::DialogAction cancel_act;
    cancel_act.id = "cancel";
    cancel_act.label = "Cancel";
    cancel_act.role = proto::dialog::ActionRole::Secondary;
    cancel_act.is_cancel = true;
    req.actions.push_back(std::move(cancel_act));

    proto::dialog::DialogAction save_act;
    save_act.id = "save";
    save_act.label = "Save";
    save_act.role = proto::dialog::ActionRole::Primary;
    save_act.is_default = true;
    req.actions.push_back(std::move(save_act));
    return req;
}

std::string DesktopPresetsStore::AllocateUniqueId(std::string_view raw_name) const
{
    const std::string base = SlugifyPresetId(raw_name);
    if (!FindById(base)) {
        return base;
    }
    for (int suffix = 2; suffix <= 999; ++suffix) {
        std::string candidate = base + "_" + std::to_string(suffix);
        if (!FindById(candidate)) {
            return candidate;
        }
    }
    return base + "_custom";
}

proto::presets::Save
DesktopPresetsStore::BuildSaveRequest(std::string_view raw_name, bool pinned,
                                      std::vector<proto::presets::PresetNode> nodes) const
{
    std::string clean_name = Trim(raw_name);
    if (clean_name.empty()) {
        clean_name = "Workspace";
    }
    if (clean_name.size() > 48U) {
        clean_name.resize(48U);
    }

    proto::presets::Save req;
    req.id = AllocateUniqueId(clean_name);
    req.name = clean_name;
    req.category = "custom";
    req.icon = "layout-bsp";
    req.pinned = pinned;
    req.pin_order = 50;
    req.nodes = std::move(nodes);
    return req;
}

} // namespace prism::desktop
