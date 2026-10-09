#pragma once

#include "prism/contracts/panel_contour.hpp"

#include <string>
#include <variant>

namespace prism::runtime {

struct ContourThemeNumber {
    std::string name;
    bool operator==(const ContourThemeNumber &) const = default;
};

using ContourNumber = std::variant<double, ContourThemeNumber>;

enum class ContourFallback { Detached };

struct ContourNumberBounds {
    double minimum{};
    double maximum{256};
    bool allow_zero{true};
    bool operator==(const ContourNumberBounds &) const = default;
};

// Owning preparation metadata. Theme references resolve on the Scene owner;
// final placement supplies the geometry used to prepare the canonical contour.
struct AttachedPanelRecipe {
    ContourNumber radius;
    ContourNumber neck_width;
    ContourNumber neck_height;
    ContourFallback fallback{ContourFallback::Detached};
    contracts::PanelNeckShape neck_shape{contracts::PanelNeckShape::SoftTab};
    ContourNumberBounds radius_bounds{};
    ContourNumberBounds neck_width_bounds{};
    ContourNumberBounds neck_height_bounds{0, 48, true};
    bool operator==(const AttachedPanelRecipe &) const = default;
};

} // namespace prism::runtime
