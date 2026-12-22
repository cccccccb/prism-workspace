#pragma once

#include "prism/contracts/types.hpp"

#include <cstdint>
#include <optional>

namespace prism::contracts {

enum class PopupAnchorAlignment : std::uint8_t { Start = 0, Center = 1, End = 2 };
enum class PopupPlacementPreference : std::uint8_t {
    Below = 0,
    Above = 1,
    Left = 2,
    Right = 3,
    Center = 4,
};

struct PopupPositionerRequest {
    LogicalRect anchor;  // Parent surface logical coordinates, before window geometry subtraction.
    LogicalSize desired; // Entire popup window geometry, including any functional attachment.
    double gap{6};
    PopupAnchorAlignment anchor_alignment{PopupAnchorAlignment::Start};
    PopupPlacementPreference placement_preference{PopupPlacementPreference::Below};
};

struct PopupPositionerRect {
    std::int32_t x{}, y{}, width{}, height{};
    bool operator==(const PopupPositionerRect &) const noexcept = default;
};

struct PopupPositioner {
    PopupPositionerRect anchor; // Parent window geometry coordinates, ready for the wire boundary.
    std::int32_t width{}, height{}, gap{};
    PopupAnchorAlignment anchor_alignment{PopupAnchorAlignment::Start};
    PopupPlacementPreference placement_preference{PopupPlacementPreference::Below};
    bool operator==(const PopupPositioner &) const noexcept = default;
};

// parent_geometry is the trusted, actually committed integer window geometry
// in parent surface coordinates, not an application-supplied output rectangle.
// This prepares preferences only; the compositor's configure is authoritative.
std::optional<PopupPositioner> PreparePopupPositioner(const PopupPositionerRequest &request,
                                                      const LogicalRect &parent_geometry) noexcept;

} // namespace prism::contracts
