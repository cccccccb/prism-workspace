#include "prism/lumen/compiler.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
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

constexpr std::array<std::pair<ui::SignalDomain, std::string_view>, 6> kDomainLabels = {{
    {ui::SignalDomain::Rest, "rest"},
    {ui::SignalDomain::Live, "live"},
    {ui::SignalDomain::Input, "input"},
    {ui::SignalDomain::Scroll, "scroll"},
    {ui::SignalDomain::Channel, "channel"},
    {ui::SignalDomain::Param, "param"},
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

struct ReactiveBehaviorReportDto {
    std::uint32_t node{0};
    std::string name;
    std::size_t channel_count{0};
    std::size_t binding_count{0};
    std::size_t watch_count{0};
    std::size_t ref_count{0};
    std::size_t total_ops{0};
    bool affects_layout{false};
    std::vector<std::string> domains;
    std::vector<std::string> motions;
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
    std::size_t reactive_behavior_count{0};
    std::size_t layout_flip_count{0};
    std::size_t shared_key_count{0};
    std::size_t model_count{0};
    std::size_t model_query_count{0};
    std::size_t model_pager_count{0};
    std::vector<ChunkReportDto> chunks;
    std::vector<SemanticReportDto> semantics;
    std::vector<ReactiveBehaviorReportDto> reactive_behaviors;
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

static void to_json(nlohmann::json &j, const ReactiveBehaviorReportDto &b)
{
    j = nlohmann::json{
        {"node", b.node},
        {"name", b.name},
        {"channel_count", b.channel_count},
        {"binding_count", b.binding_count},
        {"watch_count", b.watch_count},
        {"ref_count", b.ref_count},
        {"total_ops", b.total_ops},
        {"affects_layout", b.affects_layout},
        {"domains", b.domains},
        {"motions", b.motions},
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
        {"reactive_behavior_count", r.reactive_behavior_count},
        {"layout_flip_count", r.layout_flip_count},
        {"shared_key_count", r.shared_key_count},
        {"model_count", r.model_count},
        {"model_query_count", r.model_query_count},
        {"model_pager_count", r.model_pager_count},
        {"chunks", r.chunks},
        {"semantics", r.semantics},
        {"reactive_behaviors", r.reactive_behaviors},
    };
}

static ReactiveBehaviorReportDto BuildReactiveReport(const ir::CompiledPackageIR &ir,
                                                     std::uint32_t node_id,
                                                     const ir::ReactiveBehaviorDesc &beh)
{
    ReactiveBehaviorReportDto out;
    out.node = node_id;
    out.name = std::string(ir.String(beh.name));
    out.channel_count = beh.channels.count;
    out.binding_count = beh.bindings.count;
    out.watch_count = beh.watches.count;
    out.ref_count = beh.ref_keys.count;

    ui::SignalDomainMask mask = 0U;
    for (std::uint32_t ci = 0; ci < beh.channels.count; ++ci) {
        const auto &ch = ir.reactive_channels[beh.channels.offset + ci];
        out.total_ops += ch.target_expr.ops.count;
        mask |= ch.target_expr.domains;
        if (ch.has_snap) {
            out.total_ops += ch.snap_expr.ops.count;
            mask |= ch.snap_expr.domains;
        }
        const std::string motion(ir.String(ch.motion_name));
        if (!motion.empty() &&
            std::find(out.motions.begin(), out.motions.end(), motion) == out.motions.end()) {
            out.motions.push_back(motion);
        }
    }
    for (std::uint32_t bi = 0; bi < beh.bindings.count; ++bi) {
        const auto &b = ir.reactive_bindings[beh.bindings.offset + bi];
        out.total_ops += b.value_expr.ops.count;
        mask |= b.value_expr.domains;
        if (b.has_where) {
            out.total_ops += b.where_expr.ops.count;
            mask |= b.where_expr.domains;
        }
        if (ui::ReactivePropAffectsLayout(b.prop_kind, b.prop)) {
            out.affects_layout = true;
        }
    }
    for (std::uint32_t wi = 0; wi < beh.watches.count; ++wi) {
        const auto &w = ir.reactive_watches[beh.watches.offset + wi];
        out.total_ops += w.condition_expr.ops.count;
        mask |= w.condition_expr.domains;
    }
    for (const auto &[dom, label] : kDomainLabels) {
        if (ui::HasSignalDomain(mask, dom)) {
            out.domains.emplace_back(label);
        }
    }
    return out;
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
    dto.reactive_behavior_count = summary.reactive_behavior_count;
    dto.layout_flip_count = summary.layout_flip_count;
    dto.shared_key_count = summary.shared_key_count;
    dto.model_count = summary.model_count;
    dto.model_query_count = summary.model_query_count;
    dto.model_pager_count = summary.model_pager_count;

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

    dto.reactive_behaviors.reserve(ir.reactive_behaviors.size());
    for (std::uint32_t node_id = 0; node_id < ir.nodes.size(); ++node_id) {
        const auto &range = ir.nodes[node_id].behaviors;
        for (std::uint32_t bi = 0; bi < range.count; ++bi) {
            const std::uint32_t idx = range.offset + bi;
            if (idx < ir.reactive_behaviors.size()) {
                dto.reactive_behaviors.push_back(
                    BuildReactiveReport(ir, node_id, ir.reactive_behaviors[idx]));
            }
        }
    }

    return nlohmann::json(dto).dump(2);
}

} // namespace prism::lumen
