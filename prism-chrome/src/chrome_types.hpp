#pragma once

#include "chrome_contract.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace prism::chrome {

enum class DecorationActionKind : std::uint8_t {
    StartDrag = 0,
    LayoutHover = 1,
    LayoutLeave = 2,
    LayoutClick = 3,
    Minimize = 4,
    ToggleFullscreen = 5,
    Close = 6,
};

inline constexpr std::array<std::pair<std::string_view, DecorationActionKind>, 7>
    kDecorationActionTable = {{
        {"start_drag", DecorationActionKind::StartDrag},
        {"layout_hover", DecorationActionKind::LayoutHover},
        {"layout_leave", DecorationActionKind::LayoutLeave},
        {"layout_click", DecorationActionKind::LayoutClick},
        {"minimize", DecorationActionKind::Minimize},
        {"toggle_fullscreen", DecorationActionKind::ToggleFullscreen},
        {"close", DecorationActionKind::Close},
    }};

enum class HeaderSlot : std::uint8_t {
    Title = 0,
    Icon = 1,
    Focused = 2,
    PopoverOpen = 3,
    LayoutHovered = 4,
};

inline constexpr std::array<std::pair<HeaderSlot, std::string_view>, 5> kHeaderSlotNames = {{
    {HeaderSlot::Title, "title"},
    {HeaderSlot::Icon, "icon"},
    {HeaderSlot::Focused, "focused"},
    {HeaderSlot::PopoverOpen, "popover_open"},
    {HeaderSlot::LayoutHovered, "layout_hovered"},
}};

inline constexpr std::string_view HeaderSlotName(HeaderSlot slot) noexcept
{
    for (const auto &[key, name] : kHeaderSlotNames) {
        if (key == slot) {
            return name;
        }
    }
    return {};
}

inline std::optional<DecorationActionKind> ParseDecorationAction(std::string_view action) noexcept
{
    for (const auto &[name, kind] : kDecorationActionTable) {
        if (name == action) {
            return kind;
        }
    }
    return std::nullopt;
}

struct OwnedTemplateRow {
    std::string id;
    std::string name;
    std::vector<TemplateSlotCell> slots;

    LayoutTemplateItem AsView() const noexcept
    {
        return LayoutTemplateItem{id, name, slots};
    }
};

struct TrackedWindow {
    std::uint64_t node_id{0};
    std::string app_id;
    std::string title;
    std::string icon{"layers"};
    PrismLogicalRectV1 header_bounds{};
    bool focused{false};
    bool popover_open{false};
    bool layout_hovered{false};
    bool attached{false};
};

} // namespace prism::chrome
