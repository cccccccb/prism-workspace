#pragma once

#include "prism/contracts/theme.hpp"

#include <string>

namespace prism::portal {

struct PortalWindowConfig {
    std::string wayland_display;
    std::string font_path{}; // Empty auto-resolves via OS font catalog (Fontconfig).
    contracts::ThemeSnapshot theme;
};

} // namespace prism::portal
