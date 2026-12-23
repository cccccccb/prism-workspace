#include "mcp_provider_theme_p.hpp"
#include "prism/sdk/launch_client.hpp"
#include "prism/theme/compiler.hpp"
#include "prism/theme/motion_compiler.hpp"

#include <chrono>
#include <filesystem>

namespace prism::launcher::mcp_detail {
namespace {

std::string_view ThemeStatusName(contracts::ThemeStatus status) noexcept
{
    switch (status) {
    case contracts::ThemeStatus::Current:
        return "current";
    case contracts::ThemeStatus::Applied:
        return "applied";
    case contracts::ThemeStatus::Rejected:
        return "rejected";
    }
    return "unknown";
}

} // namespace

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
    auto listed = prism::theme::ListThemes(roots);

    std::vector<ThemeDescriptorDto> out;
    out.reserve(listed.size());
    for (auto &item : listed) {
        ThemeDescriptorDto dto;
        dto.id = std::move(item.id);
        dto.name = std::move(item.name);
        dto.extends_id = item.extends_id ? std::move(*item.extends_id) : std::string{};
        dto.motion_id = std::move(item.motion_id);
        dto.icon_theme = std::move(item.icon_theme);
        dto.source_root = item.source_root.string();
        dto.palettes.reserve(item.palettes.size());
        for (auto &pal : item.palettes) {
            dto.palettes.push_back({std::move(pal.id), std::string(FormatPolarity(pal.polarity)),
                                    std::string(FormatContrast(pal.contrast))});
        }
        out.push_back(std::move(dto));
    }
    return out;
}

std::vector<MotionDescriptorDto> CollectAvailableMotions(const std::string &themes_root)
{
    const auto primary = themes_root.empty() ? std::filesystem::path{}
                                             : prism::theme::SiblingMotionsRoot(themes_root);
    const auto roots = prism::theme::DefaultMotionSearchRoots(primary);
    auto listed = prism::theme::ListMotions(roots);

    std::vector<MotionDescriptorDto> out;
    out.reserve(listed.size());
    for (auto &item : listed) {
        out.push_back({std::move(item.id),
                       item.extends_id ? std::move(*item.extends_id) : std::string{},
                       item.reduced_motion, std::move(item.transitions),
                       std::move(item.choreographies), item.source_root.string()});
    }
    return out;
}

ThemeOutcome QueryOrSetTheme(const std::string &launch_socket, std::string_view theme_id,
                             std::string_view color_scheme, std::string_view motion_id)
{
    ThemeOutcome outcome;
    try {
        prism::sdk::LaunchClient client(launch_socket);
        const auto req = client.SelectTheme(std::string(theme_id), std::string(color_scheme),
                                            std::string(motion_id));
        if (req == 0) {
            outcome.detail = "Cannot connect to prism-launcher theme controller";
            return outcome;
        }

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        while (client.Connected() && std::chrono::steady_clock::now() < deadline) {
            client.Pump(50);
            for (const auto &ev : client.TakeThemeEvents()) {
                if (ev.request == req) {
                    outcome.status = std::string(ThemeStatusName(ev.status));
                    outcome.generation = ev.generation;
                    outcome.id = ev.id;
                    outcome.name = ev.name;
                    outcome.color_scheme = ev.color_scheme;
                    outcome.motion_id = ev.motion_id;
                    outcome.motion_override = ev.motion_override;
                    outcome.detail = ev.detail;
                    outcome.ok = (ev.status != contracts::ThemeStatus::Rejected);
                    return outcome;
                }
            }
        }

        outcome.detail = "Timed out waiting for theme acknowledgement";
        return outcome;
    } catch (const std::exception &error) {
        outcome.detail = error.what();
        return outcome;
    }
}

} // namespace prism::launcher::mcp_detail
