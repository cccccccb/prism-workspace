#pragma once

#include "prism/contracts/theme.hpp"
#include <cstdint>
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

struct MotionDescriptorDto {
    std::string id;
    std::string extends_id;
    bool reduced_motion{false};
    std::vector<std::string> transitions;
    std::vector<std::string> choreographies;
    std::string source_root;
};

struct ThemeListResultDto {
    std::vector<ThemeDescriptorDto> themes;
};

struct MotionListResultDto {
    std::vector<MotionDescriptorDto> motions;
};

struct ThemeOutcome {
    bool ok{false};
    std::string status;
    std::uint64_t generation{0};
    std::string id;
    std::string name;
    std::string color_scheme;
    std::string motion_id;
    std::string motion_override;
    std::string detail;
};

struct ThemeOverviewDto {
    bool connected{false};
    std::string id;
    std::string name;
    std::string color_scheme;
    std::string motion_id;
    std::string motion_override;
    std::uint64_t generation{0};
    std::vector<ThemeDescriptorDto> available_themes;
    std::vector<MotionDescriptorDto> available_motions;
};

struct ThemeControlResultDto {
    std::string status;
    std::uint64_t generation{0};
    std::string id;
    std::string name;
    std::string color_scheme;
    std::string motion_id;
    std::string motion_override;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(PaletteDescriptorDto, id, polarity, contrast)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(ThemeDescriptorDto, id, name, extends_id, motion_id, icon_theme,
                                   palettes, source_root)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(MotionDescriptorDto, id, extends_id, reduced_motion, transitions,
                                   choreographies, source_root)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(ThemeListResultDto, themes)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(MotionListResultDto, motions)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(ThemeOverviewDto, connected, id, name, color_scheme, motion_id,
                                   motion_override, generation, available_themes, available_motions)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(ThemeControlResultDto, status, generation, id, name,
                                   color_scheme, motion_id, motion_override)

std::string_view FormatPolarity(contracts::ThemePolarity polarity) noexcept;
std::string_view FormatContrast(contracts::ThemeContrast contrast) noexcept;
std::vector<ThemeDescriptorDto> CollectAvailableThemes(const std::string &themes_root);
std::vector<MotionDescriptorDto> CollectAvailableMotions(const std::string &themes_root);
ThemeOutcome QueryOrSetTheme(const std::string &launch_socket, std::string_view theme_id,
                             std::string_view color_scheme, std::string_view motion_id);

} // namespace prism::launcher::mcp_detail
