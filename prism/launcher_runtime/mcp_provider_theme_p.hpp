#pragma once

#include "prism/contracts/theme.hpp"
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace prism::launcher::mcp_detail {

struct PaletteDescriptorDto {
    std::string id;
    std::string polarity;
    std::string contrast;
};

struct ThemeDescriptorDto {
    std::string id;
    std::string name;
    std::string extends_id;
    std::string motion_id;
    std::string icon_theme;
    std::vector<PaletteDescriptorDto> palettes;
    std::string source_root;
};

struct ThemeListResultDto {
    std::vector<ThemeDescriptorDto> themes;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(PaletteDescriptorDto, id, polarity, contrast)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(ThemeDescriptorDto, id, name, extends_id, motion_id, icon_theme,
                                   palettes, source_root)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(ThemeListResultDto, themes)

std::string_view FormatPolarity(contracts::ThemePolarity polarity) noexcept;
std::string_view FormatContrast(contracts::ThemeContrast contrast) noexcept;
std::vector<ThemeDescriptorDto> CollectAvailableThemes(const std::string &themes_root);

} // namespace prism::launcher::mcp_detail
