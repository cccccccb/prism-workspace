#include "prism/contracts/layout_template_loader.hpp"

#include <cstdlib>
#include <fstream>
#include <nlohmann/json.hpp>
#include <set>

namespace prism::contracts {
namespace {

struct TemplateNodeDto {
    bool is_split{false};
    std::string axis{"horizontal"};
    double ratio{0.5};
    std::uint32_t first{0U};
    std::uint32_t second{0U};
    std::uint32_t slot_index{0U};
};

struct TemplateDto {
    std::string id;
    std::string name;
    std::uint32_t slots{0U};
    std::vector<TemplateNodeDto> nodes;
};

struct CatalogDto {
    std::vector<TemplateDto> templates;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(TemplateNodeDto, is_split, axis, ratio, first,
                                                second, slot_index)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(TemplateDto, id, name, slots, nodes)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(CatalogDto, templates)

std::optional<LayoutArrangement> ParseTemplateAxis(std::string_view axis) noexcept
{
    if (axis == "horizontal") {
        return LayoutArrangement::Horizontal;
    }
    if (axis == "vertical") {
        return LayoutArrangement::Vertical;
    }
    return std::nullopt;
}

std::vector<std::filesystem::path> CandidateTemplatePaths()
{
    std::vector<std::filesystem::path> paths;
    if (const char *xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) {
        paths.emplace_back(std::filesystem::path(xdg) / "prism" / "wm" / "layout_templates.json");
    } else if (const char *home = std::getenv("HOME"); home && *home) {
        paths.emplace_back(std::filesystem::path(home) / ".config" / "prism" / "wm" /
                           "layout_templates.json");
    }
    if (const char *data_dirs = std::getenv("XDG_DATA_DIRS"); data_dirs && *data_dirs) {
        std::string_view remaining(data_dirs);
        while (!remaining.empty()) {
            const auto colon = remaining.find(':');
            const auto part =
                colon == std::string_view::npos ? remaining : remaining.substr(0, colon);
            if (!part.empty()) {
                paths.emplace_back(std::filesystem::path(part) / "prism" / "wm" /
                                   "layout_templates.json");
            }
            if (colon == std::string_view::npos) {
                break;
            }
            remaining.remove_prefix(colon + 1U);
        }
    }
    if (const char *asset_root = std::getenv("PRISM_ASSET_ROOT"); asset_root && *asset_root) {
        paths.emplace_back(std::filesystem::path(asset_root) / "wm" / "layout_templates.json");
    }
    std::error_code exe_ec;
    const auto self_exe = std::filesystem::canonical("/proc/self/exe", exe_ec);
    if (!exe_ec && self_exe.has_parent_path() && self_exe.parent_path().has_parent_path()) {
        paths.emplace_back(self_exe.parent_path().parent_path() / "share" / "prism" / "wm" /
                           "layout_templates.json");
    }
#ifdef PRISM_INSTALL_WM_DATA_DIR
    paths.emplace_back(std::filesystem::path(PRISM_INSTALL_WM_DATA_DIR) / "layout_templates.json");
#endif
    paths.emplace_back("/usr/share/prism/wm/layout_templates.json");
    paths.emplace_back("/usr/local/share/prism/wm/layout_templates.json");
#ifdef PRISM_SOURCE_WM_DATA_DIR
    paths.emplace_back(std::filesystem::path(PRISM_SOURCE_WM_DATA_DIR) / "layout_templates.json");
#endif
    return paths;
}

} // namespace

std::optional<LayoutTemplateCatalog> LoadLayoutTemplateCatalog(const std::filesystem::path &path)
{
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
        return std::nullopt;
    }

    std::ifstream in(path);
    if (!in.is_open()) {
        return std::nullopt;
    }

    CatalogDto dto;
    try {
        nlohmann::json parsed;
        in >> parsed;
        dto = parsed.get<CatalogDto>();
    } catch (const std::exception &) {
        return std::nullopt;
    }

    LayoutTemplateCatalog catalog;
    std::set<std::string> seen_ids;
    for (const auto &entry : dto.templates) {
        if (catalog.templates.size() >= kMaxLayoutTemplates) {
            break;
        }
        LayoutTemplate tmpl;
        tmpl.id = entry.id;
        tmpl.name = entry.name;
        tmpl.slot_count = entry.slots;
        tmpl.nodes.reserve(entry.nodes.size());
        bool valid_axes = true;
        for (const auto &src : entry.nodes) {
            LayoutTemplateNode dst;
            dst.is_split = src.is_split;
            if (src.is_split) {
                const auto parsed_axis = ParseTemplateAxis(src.axis);
                if (!parsed_axis) {
                    valid_axes = false;
                    break;
                }
                dst.axis = *parsed_axis;
            } else {
                dst.axis = LayoutArrangement::None;
            }
            dst.ratio = src.ratio;
            dst.first_child = src.first;
            dst.second_child = src.second;
            dst.slot_index = src.slot_index;
            tmpl.nodes.push_back(dst);
        }
        if (valid_axes && ValidateLayoutTemplate(tmpl) && seen_ids.insert(tmpl.id).second) {
            catalog.templates.push_back(std::move(tmpl));
        }
    }

    if (catalog.templates.empty()) {
        return std::nullopt;
    }
    return catalog;
}

LayoutTemplateCatalog LoadDefaultLayoutTemplateCatalog()
{
    for (const auto &candidate : CandidateTemplatePaths()) {
        if (auto loaded = LoadLayoutTemplateCatalog(candidate)) {
            return std::move(*loaded);
        }
    }
    return {};
}

} // namespace prism::contracts
