#include "lowerer_p.hpp"

#include <algorithm>
#include <array>
#include <tuple>

namespace prism::lumen {

namespace {

static ir::Purity CombinePurity(ir::Purity lhs, ir::Purity rhs) noexcept
{
    return static_cast<ir::Purity>(
        std::max(static_cast<std::uint8_t>(lhs), static_cast<std::uint8_t>(rhs)));
}

static bool NodeHasChildReactiveBinding(const ir::CompiledPackageIR &ir,
                                        const ir::TemplateNode &node) noexcept
{
    for (std::uint32_t bi = 0; bi < node.behaviors.count; ++bi) {
        const auto &beh = ir.reactive_behaviors[node.behaviors.offset + bi];
        for (std::uint32_t ki = 0; ki < beh.bindings.count; ++ki) {
            if (ir.reactive_bindings[beh.bindings.offset + ki].target_kind ==
                ui::ReactiveTargetKind::Child) {
                return true;
            }
        }
    }
    return false;
}

static bool NodeHasFixedSize(const ir::CompiledPackageIR &ir, std::uint32_t node_id) noexcept
{
    return ir.nodes[node_id].fixed_size;
}

static const ir::PropAssign *FindStaticProp(const ir::CompiledPackageIR &ir, std::uint32_t node_id,
                                            ir::PropId prop) noexcept
{
    const auto &range = ir.nodes[node_id].static_props;
    for (std::uint32_t i = 0; i < range.count; ++i) {
        const auto &assign = ir.static_props[range.offset + i];
        if (assign.prop == prop) {
            return &assign;
        }
    }
    return nullptr;
}

static const ir::DynamicBinding *FindDynamicProp(const ir::CompiledPackageIR &ir,
                                                 std::uint32_t node_id, ir::PropId prop) noexcept
{
    const auto &range = ir.nodes[node_id].dynamic_bindings;
    for (std::uint32_t i = 0; i < range.count; ++i) {
        const auto &binding = ir.dyn_bindings[range.offset + i];
        if (binding.prop == prop) {
            return &binding;
        }
    }
    return nullptr;
}

class ChunkPartitioner {
public:
    ChunkPartitioner(ir::CompiledPackageIR &ir, const std::vector<std::uint32_t> &subtree_nodes,
                     const std::vector<std::uint16_t> &subtree_draws,
                     const std::vector<bool> &subtree_text_input,
                     const std::vector<bool> &subtree_video_surface)
        : ir_(ir), subtree_nodes_(subtree_nodes), subtree_draws_(subtree_draws),
          subtree_text_input_(subtree_text_input), subtree_video_surface_(subtree_video_surface)
    {
    }

    void Partition(std::uint32_t node_id, std::uint32_t active_chunk, bool inside_static_chunk)
    {
        auto &node = ir_.nodes[node_id];
        const bool is_root = node.parent == ir::kInvalidIndex;
        const bool uncacheable =
            node.has_backdrop || subtree_text_input_[node_id] || subtree_video_surface_[node_id];
        const bool is_static_hoist = !inside_static_chunk && !is_root &&
                                     node.purity != ir::Purity::Dynamic &&
                                     subtree_draws_[node_id] >= 2U && !uncacheable;
        const bool is_isolated_container =
            !inside_static_chunk &&
            (is_root || node.kind == ir::ControlKind::KeyedList ||
             (node.kind == ir::ControlKind::Card && subtree_draws_[node_id] >= 4U && !uncacheable));

        std::uint32_t chunk_id = active_chunk;
        bool child_inside_static = inside_static_chunk;
        if (chunk_id == ir::kInvalidIndex || is_static_hoist || is_isolated_container) {
            chunk_id = CreateChunk(node_id, node);
            child_inside_static =
                ir_.chunks[chunk_id].cache_hint == ir::CacheEligibility::StaticChunk;
        }

        node.chunk_id = chunk_id;
        for (std::uint32_t child = node.first_child; child != ir::kInvalidIndex;
             child = ir_.nodes[child].next_sibling) {
            Partition(child, chunk_id, child_inside_static);
        }
    }

private:
    std::uint32_t CreateChunk(std::uint32_t node_id, const ir::TemplateNode &node)
    {
        const std::uint32_t chunk_id = static_cast<std::uint32_t>(ir_.chunks.size());

        // Never admit VideoSurface (zero-copy wl_subsurface / DMA-BUF) into Skia PaintLayerCache.
        const bool uncacheable =
            node.has_backdrop || subtree_text_input_[node_id] || subtree_video_surface_[node_id];
        ir::CacheEligibility eligibility = ir::CacheEligibility::None;
        if (!uncacheable) {
            if (node.purity != ir::Purity::Dynamic && subtree_draws_[node_id] >= 2U) {
                eligibility = ir::CacheEligibility::StaticChunk;
            } else if (subtree_draws_[node_id] >= 4U) {
                eligibility = ir::CacheEligibility::SubtreeBoundary;
            }
        }

        ir_.chunks.push_back({node_id, subtree_nodes_[node_id], node.purity, eligibility,
                              subtree_draws_[node_id], node.has_backdrop,
                              subtree_text_input_[node_id], node.needs_presentation_scope});
        return chunk_id;
    }

    ir::CompiledPackageIR &ir_;
    const std::vector<std::uint32_t> &subtree_nodes_;
    const std::vector<std::uint16_t> &subtree_draws_;
    const std::vector<bool> &subtree_text_input_;
    const std::vector<bool> &subtree_video_surface_;
};

} // namespace

void IrLowerer::RunPostLoweringPasses()
{
    ComputeNodePurityAndFlags();
    BuildChunks();
    BuildSlotDependencyTable();
    BuildSemanticProjection();
}

void IrLowerer::ComputeNodePurityAndFlags()
{
    for (std::size_t idx = ir_.nodes.size(); idx > 0; --idx) {
        const std::uint32_t node_id = static_cast<std::uint32_t>(idx - 1);
        auto &node = ir_.nodes[node_id];

        ir::Purity purity = ir::Purity::PureStatic;
        if (node_uses_theme_[node_id]) {
            purity = CombinePurity(purity, ir::Purity::ThemeOnly);
        }

        if (node.preset_id != ir::kInvalidIndex) {
            const auto &preset = ir_.presets[node.preset_id];
            if (preset.state_overrides.count > 0 || preset.focus_ring.enabled) {
                purity = CombinePurity(purity, ir::Purity::InteractiveOnly);
            } else if (preset.base_props.count > 0) {
                purity = CombinePurity(purity, ir::Purity::ThemeOnly);
            }
        }

        const bool has_layout_motion = node.layout_motion.length > 0U ||
                                       (node.preset_id != ir::kInvalidIndex &&
                                        ir_.presets[node.preset_id].layout_motion.length > 0U);
        if (node.dynamic_bindings.count > 0 || node.behaviors.count > 0 || has_layout_motion ||
            node.shared_key_expr != ir::kInvalidIndex ||
            node.kind == ir::ControlKind::Conditional || node.kind == ir::ControlKind::KeyedList ||
            node.kind == ir::ControlKind::TextArea || node.kind == ir::ControlKind::TextField ||
            node.kind == ir::ControlKind::VideoSurface) {
            purity = ir::Purity::Dynamic;
        }

        for (std::uint32_t child = node.first_child; child != ir::kInvalidIndex;
             child = ir_.nodes[child].next_sibling) {
            purity = CombinePurity(purity, ir_.nodes[child].purity);
            node.has_backdrop = node.has_backdrop || ir_.nodes[child].has_backdrop;
        }

        node.purity = purity;
    }

    // Prevent StaticChunk hoisting on direct children driven by parent reactive child behaviors.
    for (std::uint32_t node_id = 0; node_id < ir_.nodes.size(); ++node_id) {
        if (!NodeHasChildReactiveBinding(ir_, ir_.nodes[node_id])) {
            continue;
        }
        for (std::uint32_t child = ir_.nodes[node_id].first_child; child != ir::kInvalidIndex;
             child = ir_.nodes[child].next_sibling) {
            ir_.nodes[child].purity = ir::Purity::Dynamic;
        }
    }
}

void IrLowerer::BuildChunks()
{
    std::vector<std::uint32_t> subtree_nodes(ir_.nodes.size(), 1U);
    std::vector<std::uint16_t> subtree_draws(ir_.nodes.size(), 0U);
    std::vector<bool> subtree_text_input(ir_.nodes.size(), false);
    std::vector<bool> subtree_video_surface(ir_.nodes.size(), false);

    for (std::size_t idx = ir_.nodes.size(); idx > 0; --idx) {
        const std::uint32_t node_id = static_cast<std::uint32_t>(idx - 1);
        const auto &node = ir_.nodes[node_id];
        const auto *desc = DescribeControl(node.kind);

        std::uint16_t draws = desc ? desc->base_draw_estimate : 0U;
        bool has_input = desc ? desc->text_input : false;
        bool has_video = node.kind == ir::ControlKind::VideoSurface;
        std::uint32_t count = 1U;

        for (std::uint32_t child = node.first_child; child != ir::kInvalidIndex;
             child = ir_.nodes[child].next_sibling) {
            count += subtree_nodes[child];
            draws = static_cast<std::uint16_t>(
                std::min<std::uint32_t>(65535U, draws + subtree_draws[child]));
            has_input = has_input || subtree_text_input[child];
            has_video = has_video || subtree_video_surface[child];
        }

        subtree_nodes[node_id] = count;
        subtree_draws[node_id] = draws;
        subtree_text_input[node_id] = has_input;
        subtree_video_surface[node_id] = has_video;
    }

    ChunkPartitioner partitioner(ir_, subtree_nodes, subtree_draws, subtree_text_input,
                                 subtree_video_surface);
    if (ir_.root_node != ir::kInvalidIndex) {
        partitioner.Partition(ir_.root_node, ir::kInvalidIndex, false);
    }
    for (const auto &region : ir_.regions) {
        if (region.root_node != ir::kInvalidIndex) {
            partitioner.Partition(region.root_node, ir::kInvalidIndex, false);
        }
    }
}

void IrLowerer::BuildSlotDependencyTable()
{
    ir_.slot_deps.reserve(pending_deps_.size());
    for (const auto &dep : pending_deps_) {
        ir::ImpactFlags impact = dep.impact;
        if (impact == ir::ImpactFlags::LocalLayout && NodeHasFixedSize(ir_, dep.template_node)) {
            impact = ir::ImpactFlags::PaintOnly;
        }
        ir_.slot_deps.push_back({dep.slot_id, dep.template_node, dep.binding_index,
                                 ir_.nodes[dep.template_node].chunk_id, impact});
    }

    std::sort(ir_.slot_deps.begin(), ir_.slot_deps.end(),
              [](const ir::SlotDepEdge &a, const ir::SlotDepEdge &b) {
                  return std::tie(a.slot_id, a.chunk_id, a.template_node, a.binding_index) <
                         std::tie(b.slot_id, b.chunk_id, b.template_node, b.binding_index);
              });
}

void IrLowerer::BuildSemanticProjection()
{
    for (std::uint32_t node_id = 0; node_id < ir_.nodes.size(); ++node_id) {
        const auto &node = ir_.nodes[node_id];
        const auto *desc = DescribeControl(node.kind);

        const auto *explicit_expose = FindStaticProp(ir_, node_id, ir::PropId::A11yExpose);
        if (explicit_expose && explicit_expose->value.kind == ir::ValueKind::Bool &&
            explicit_expose->value.u32_a == 0U) {
            continue;
        }

        ir::A11yRole role = desc ? desc->default_role : ir::A11yRole::None;
        if (const auto *role_prop = FindStaticProp(ir_, node_id, ir::PropId::A11yRole)) {
            role = static_cast<ir::A11yRole>(role_prop->value.u32_a);
        }

        const bool has_explicit_expose = explicit_expose &&
                                         explicit_expose->value.kind == ir::ValueKind::Bool &&
                                         explicit_expose->value.u32_a != 0U;
        const bool is_interactive = desc && desc->interactive;

        if (!has_explicit_expose && !is_interactive && role == ir::A11yRole::None) {
            continue;
        }

        ir::SemanticNodeDesc sem;
        sem.template_node = node_id;
        sem.role = role;

        if (const auto *label_static = FindStaticProp(ir_, node_id, ir::PropId::A11yLabel);
            label_static && label_static->value.kind == ir::ValueKind::String) {
            sem.static_label = {label_static->value.u32_a, label_static->value.u32_b};
        } else if (const auto *label_dyn = FindDynamicProp(ir_, node_id, ir::PropId::A11yLabel)) {
            sem.dynamic_label_expr = label_dyn->expr_index;
        } else if (const auto *tip = FindStaticProp(ir_, node_id, ir::PropId::Tooltip);
                   tip && tip->value.kind == ir::ValueKind::String) {
            sem.static_label = {tip->value.u32_a, tip->value.u32_b};
        }

        static constexpr std::array<ir::PropId, 4> kSemanticActionProps = {
            ir::PropId::Action,
            ir::PropId::OnCommit,
            ir::PropId::OnEdit,
            ir::PropId::OnChange,
        };

        for (const ir::PropId prop : kSemanticActionProps) {
            const auto *action_prop = FindStaticProp(ir_, node_id, prop);
            if (action_prop && action_prop->value.kind == ir::ValueKind::ActionCall) {
                sem.action_call_index = action_prop->value.u32_a;
                break;
            }
        }

        if (const auto *sel_dyn = FindDynamicProp(ir_, node_id, ir::PropId::A11ySelected)) {
            sem.selected_expr = sel_dyn->expr_index;
        }

        ir_.semantic_nodes.push_back(sem);
    }
}

} // namespace prism::lumen
