#include "prism/lumen/compiler.hpp"

#include <nlohmann/json.hpp>

#include <array>
#include <string>
#include <utility>
#include <vector>

namespace prism::lumen {

namespace {

constexpr std::array<std::pair<ir::Purity, std::string_view>, 4> kPurityLabels = {{
    {ir::Purity::PureStatic, "pure_static"},
    {ir::Purity::ThemeOnly, "theme_only"},
    {ir::Purity::InteractiveOnly, "interactive_only"},
    {ir::Purity::Dynamic, "dynamic"},
}};

constexpr std::array<std::pair<ir::CacheEligibility, std::string_view>, 3> kCacheLabels = {{
    {ir::CacheEligibility::None, "none"},
    {ir::CacheEligibility::StaticChunk, "static_chunk"},
    {ir::CacheEligibility::SubtreeBoundary, "subtree_boundary"},
}};

constexpr std::array<std::pair<ir::A11yRole, std::string_view>, 15> kRoleLabels = {{
    {ir::A11yRole::None, "none"},
    {ir::A11yRole::Window, "window"},
    {ir::A11yRole::Toolbar, "toolbar"},
    {ir::A11yRole::Button, "button"},
    {ir::A11yRole::Tab, "tab"},
    {ir::A11yRole::Textbox, "textbox"},
    {ir::A11yRole::List, "list"},
    {ir::A11yRole::ListItem, "listitem"},
    {ir::A11yRole::Toggle, "toggle"},
    {ir::A11yRole::Slider, "slider"},
    {ir::A11yRole::Status, "status"},
    {ir::A11yRole::Dialog, "dialog"},
    {ir::A11yRole::Menu, "menu"},
    {ir::A11yRole::MenuItem, "menuitem"},
    {ir::A11yRole::Heading, "heading"},
}};

template <typename EnumT, std::size_t N>
static std::string_view LookupEnumLabel(const std::array<std::pair<EnumT, std::string_view>, N> &t,
                                        EnumT value, std::string_view fallback) noexcept
{
    for (const auto &[k, label] : t) {
        if (k == value) {
            return label;
        }
    }
    return fallback;
}

struct ChunkReportDto {
    std::uint32_t chunk_id{0};
    std::uint32_t root_node{0};
    std::uint32_t node_count{0};
    std::string purity;
    std::string cache_hint;
    std::uint16_t estimated_draws{0};
    bool needs_presentation_scope{false};
};

struct SemanticReportDto {
    std::uint32_t node{0};
    std::string role;
    std::string label;
    bool dynamic_label{false};
    bool has_action{false};
};

struct IRReportDto {
    std::string app_name;
    std::string kind;
    std::string content_digest;
    std::size_t encoded_bytes{0};
    std::size_t string_pool_bytes{0};
    std::size_t node_count{0};
    std::size_t preset_count{0};
    std::size_t slot_count{0};
    std::size_t action_count{0};
    std::size_t region_count{0};
    std::size_t keyed_list_count{0};
    std::size_t expr_count{0};
    std::size_t slot_dep_count{0};
    std::size_t chunk_count{0};
    std::size_t static_chunk_count{0};
    std::size_t cache_boundary_count{0};
    std::size_t semantic_node_count{0};
    std::size_t asset_count{0};
    std::vector<ChunkReportDto> chunks;
    std::vector<SemanticReportDto> semantics;
};

static std::string_view PurityLabel(ir::Purity p) noexcept
{
    return LookupEnumLabel(kPurityLabels, p, "unknown");
}

static std::string_view CacheLabel(ir::CacheEligibility c) noexcept
{
    return LookupEnumLabel(kCacheLabels, c, "none");
}

static std::string_view RoleLabel(ir::A11yRole role) noexcept
{
    return LookupEnumLabel(kRoleLabels, role, "none");
}

static void to_json(nlohmann::json &j, const ChunkReportDto &c)
{
    j = nlohmann::json{
        {"chunk_id", c.chunk_id},
        {"root_node", c.root_node},
        {"node_count", c.node_count},
        {"purity", c.purity},
        {"cache_hint", c.cache_hint},
        {"estimated_draws", c.estimated_draws},
        {"needs_presentation_scope", c.needs_presentation_scope},
    };
}

static void to_json(nlohmann::json &j, const SemanticReportDto &s)
{
    j = nlohmann::json{
        {"node", s.node},
        {"role", s.role},
        {"label", s.label},
        {"dynamic_label", s.dynamic_label},
        {"has_action", s.has_action},
    };
}

static void to_json(nlohmann::json &j, const IRReportDto &r)
{
    j = nlohmann::json{
        {"app_name", r.app_name},
        {"kind", r.kind},
        {"content_digest", r.content_digest},
        {"encoded_bytes", r.encoded_bytes},
        {"string_pool_bytes", r.string_pool_bytes},
        {"node_count", r.node_count},
        {"preset_count", r.preset_count},
        {"slot_count", r.slot_count},
        {"action_count", r.action_count},
        {"region_count", r.region_count},
        {"keyed_list_count", r.keyed_list_count},
        {"expr_count", r.expr_count},
        {"slot_dep_count", r.slot_dep_count},
        {"chunk_count", r.chunk_count},
        {"static_chunk_count", r.static_chunk_count},
        {"cache_boundary_count", r.cache_boundary_count},
        {"semantic_node_count", r.semantic_node_count},
        {"asset_count", r.asset_count},
        {"chunks", r.chunks},
        {"semantics", r.semantics},
    };
}

} // namespace

std::string FormatIRReportJson(const ir::CompiledPackageIR &ir, const ir::IRSummary &summary)
{
    IRReportDto dto;
    dto.app_name = std::string(ir.String(ir.app_name));
    dto.kind = ir.kind == ir::PackageKind::Preview ? "preview" : "app";
    dto.content_digest = ir::FormatDigestHex(ir.content_digest);
    dto.encoded_bytes = summary.encoded_bytes;
    dto.string_pool_bytes = summary.string_pool_bytes;
    dto.node_count = summary.node_count;
    dto.preset_count = summary.preset_count;
    dto.slot_count = summary.slot_count;
    dto.action_count = summary.action_count;
    dto.region_count = summary.region_count;
    dto.keyed_list_count = summary.keyed_list_count;
    dto.expr_count = summary.expr_count;
    dto.slot_dep_count = summary.slot_dep_count;
    dto.chunk_count = summary.chunk_count;
    dto.static_chunk_count = summary.static_chunk_count;
    dto.cache_boundary_count = summary.cache_boundary_count;
    dto.semantic_node_count = summary.semantic_node_count;
    dto.asset_count = summary.asset_count;

    dto.chunks.reserve(ir.chunks.size());
    for (std::uint32_t i = 0; i < ir.chunks.size(); ++i) {
        const auto &c = ir.chunks[i];
        dto.chunks.push_back({i, c.root_node, c.node_count, std::string(PurityLabel(c.purity)),
                              std::string(CacheLabel(c.cache_hint)), c.estimated_draws,
                              c.needs_presentation_scope});
    }

    dto.semantics.reserve(ir.semantic_nodes.size());
    for (const auto &s : ir.semantic_nodes) {
        dto.semantics.push_back({s.template_node, std::string(RoleLabel(s.role)),
                                 std::string(ir.String(s.static_label)),
                                 s.dynamic_label_expr != ir::kInvalidIndex,
                                 s.action_call_index != ir::kInvalidIndex});
    }

    return nlohmann::json(dto).dump(2);
}

} // namespace prism::lumen
