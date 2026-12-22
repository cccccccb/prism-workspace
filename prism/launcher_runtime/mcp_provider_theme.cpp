#include "mcp_provider_theme_p.hpp"
#include "prism/theme/compiler.hpp"

#include <filesystem>

namespace prism::launcher::mcp_detail {

std::string_view FormatPolarity(contracts::ThemePolarity polarity) noexcept
{
    return polarity == contracts::ThemePolarity::Light ? "light" : "dark";
}

std::string_view FormatContrast(contracts::ThemeContrast contrast) noexcept
{
    return contrast == contracts::ThemeContrast::High ? "high" : "normal";
}

std::vector<ThemeDescriptorDto> CollectAvailableThemes(const std::string &themes_root)
{
    const auto primary =
        themes_root.empty() ? std::filesystem::path{} : std::filesystem::path(themes_root);
    const auto roots = prism::theme::DefaultThemeSearchRoots(primary);
    const auto listed = prism::theme::ListThemes(roots);

    std::vector<ThemeDescriptorDto> out;
    out.reserve(listed.size());
    for (const auto &item : listed) {
        ThemeDescriptorDto dto;
        dto.id = item.id;
        dto.name = item.name;
        dto.extends_id = item.extends_id.value_or("");
        dto.motion_id = item.motion_id;
        dto.icon_theme = item.icon_theme;
        dto.source_root = item.source_root.string();
        dto.palettes.reserve(item.palettes.size());
        for (const auto &pal : item.palettes) {
            dto.palettes.push_back({pal.id, std::string(FormatPolarity(pal.polarity)),
                                    std::string(FormatContrast(pal.contrast))});
        }
        out.push_back(std::move(dto));
    }
    return out;
}

} // namespace prism::launcher::mcp_detail
