#pragma once

#include "prism/ui/reactive_schema.hpp"
#include "prism/ui/ui_enums.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace prism::ir {

inline constexpr std::uint32_t kPirMagic = 0x52495050U; // "PPIR"
inline constexpr std::uint32_t kPirFormatVersion = 1U;
inline constexpr std::uint32_t kInvalidIndex = 0xFFFFFFFFU;
inline constexpr std::uint32_t kMaxExprSteps = 64U;
inline constexpr std::uint32_t kMaxExprDepth = 32U;

struct Sha256Digest {
    std::array<std::uint8_t, 32> bytes{};

    bool operator==(const Sha256Digest &) const = default;
};

struct StringSlice {
    std::uint32_t offset{0};
    std::uint32_t length{0};

    bool operator==(const StringSlice &) const = default;
};

struct IndexRange {
    std::uint32_t offset{0};
    std::uint32_t count{0};

    bool operator==(const IndexRange &) const = default;
};

enum class PackageKind : std::uint8_t {
    App = 0,
    Preview = 1,
    Theme = 2,
    Motion = 3,
};

using RegionPhase = prism::ui::RegionPhase;
using ValueType = prism::ui::ValueType;
using ControlKind = prism::ui::ControlKind;
using PropId = prism::ui::PropId;
using StateTrigger = prism::ui::StateTrigger;
using A11yRole = prism::ui::A11yRole;

enum class Purity : std::uint8_t {
    PureStatic = 0,
    ThemeOnly = 1,
    InteractiveOnly = 2,
    Dynamic = 3,
};

using ImpactFlags = prism::ui::ImpactFlags;
using prism::ui::HasImpact;

enum class CacheEligibility : std::uint8_t {
    None = 0,
    StaticChunk = 1,
    SubtreeBoundary = 2,
};

enum class ValueKind : std::uint8_t {
    Null = 0,
    Number,
    Bool,
    String,
    Color,
    Enum,
    ThemeToken,
    AssetId,
    Gradient,
    ActionCall,
    LocalMutation,
};

struct ScalarValue {
    ValueKind kind{ValueKind::Null};
    double number_value{0.0};
    std::uint32_t u32_a{0};
    std::uint32_t u32_b{0};

    bool operator==(const ScalarValue &) const = default;
};

enum class BuiltinFn : std::uint16_t {
    Min = 0,
    Max,
    Clamp,
    Abs,
    Round,
    Floor,
    Ceil,
    Len,
    Empty,
    Format,
    Alpha,
    Sin,
    Cos,
    Tan,
    Sqrt,
    Pow,
    Exp,
    Lerp,
    Smoothstep,
    Remap,
    Sign,
    Contains,
    ContainsCi,
    Count,
};

enum class ModelMetricKind : std::uint8_t {
    ModelCount = 0,
    ModelEmpty = 1,
    QueryCount = 2,
    QueryEmpty = 3,
    PagerCount = 4,
    PagerTotalCount = 5,
    PagerPage = 6,
    PagerPageCount = 7,
    PagerHasPrev = 8,
    PagerHasNext = 9,
    PagerEmpty = 10,
    Count = 11,
};

enum class ListSourceKind : std::uint8_t {
    SlotList = 0,
    ModelItems = 1,
    ModelQuery = 2,
    ModelPagerItems = 3,
    ModelPagerPages = 4,
    NestedField = 5,
};

enum class ExprOpCode : std::uint8_t {
    PushNumber = 0,
    PushBool,
    PushString,
    PushColor,
    PushEnum,
    PushThemeToken,
    PushAsset,
    PushGradient,
    LoadSlot,
    LoadItemField,
    LoadLoopIndex,
    LoadLoopCount,
    LoadModelMetric,
    Not,
    Neg,
    And,
    Or,
    Eq,
    Ne,
    Lt,
    Le,
    Gt,
    Ge,
    Add,
    Sub,
    Mul,
    Div,
    Mod,
    Select,
    ToString,
    Concat,
    CallBuiltin,
};

struct ExprOp {
    ExprOpCode opcode{ExprOpCode::PushBool};
    std::uint32_t arg_a{0};
    std::uint32_t arg_b{0};
    double number_arg{0.0};
};

struct ExprSlice {
    IndexRange ops{};
    ValueType result_type{ValueType::Void};
    std::uint16_t max_stack{0};
    std::uint16_t step_count{0};
};

struct PropAssign {
    PropId prop{PropId::Width};
    ScalarValue value{};
};

struct StateOverrideDesc {
    StateTrigger trigger{StateTrigger::Hovered};
    IndexRange props{};
};

struct TransitionDesc {
    PropId prop{PropId::Background};
    StringSlice motion_name{};
};

struct FocusRingDesc {
    bool enabled{false};
    double corner_radius{0.0};
    double border_width{1.5};
    StringSlice border_color_token{};
    StringSlice motion_name{};
};

struct LifecyclePoseDesc {
    IndexRange props{};
    StringSlice motion_name{};

    bool Empty() const noexcept
    {
        return props.count == 0U;
    }
};

struct ReactiveOpDesc {
    ui::ReactiveOpCode opcode{ui::ReactiveOpCode::PushConst};
    std::uint16_t arg_a{0};
    std::uint16_t arg_b{0};
    double imm{0.0};
};

struct ReactiveExprDesc {
    IndexRange ops{};
    std::uint16_t max_stack{0};
    std::uint8_t local_count{0};
    ui::SignalDomainMask domains{0};
};

struct ReactiveChannelDesc {
    StringSlice name{};
    ReactiveExprDesc target_expr{};
    StringSlice motion_name{};
    double follow_ratio{0.0};
    double follow_damping{0.96};
    bool has_snap{false};
    ReactiveExprDesc snap_expr{};
};

struct ReactiveBindingDesc {
    ui::ReactiveTargetKind target_kind{ui::ReactiveTargetKind::Self};
    ui::ReactivePropKind prop_kind{ui::ReactivePropKind::DslProperty};
    PropId prop{PropId::Opacity};
    ReactiveExprDesc value_expr{};
    bool has_where{false};
    ReactiveExprDesc where_expr{};
};

struct ReactiveWatchDesc {
    ReactiveExprDesc condition_expr{};
    ui::ReactiveWatchEventKind event_kind{ui::ReactiveWatchEventKind::None};
    std::uint32_t event_target_id{kInvalidIndex};
};

struct ReactiveBehaviorDesc {
    StringSlice name{};
    IndexRange params{};
    IndexRange ref_keys{};
    IndexRange channels{};
    IndexRange bindings{};
    IndexRange watches{};
    double pad_cross_neg{0.0};
    double pad_cross_pos{0.0};
    double pad_main{0.0};
};

struct PresetDesc {
    StringSlice name{};
    IndexRange base_props{};
    IndexRange state_overrides{};
    IndexRange transitions{};
    StringSlice layout_motion{};
    FocusRingDesc focus_ring{};
    LifecyclePoseDesc enter_pose{};
    LifecyclePoseDesc exit_pose{};
};

struct AssetDesc {
    StringSlice logical_path{};
    StringSlice resolved_relative_path{};
    Sha256Digest content_digest{};
};

struct CompiledGradientStopDesc {
    double offset{0.0};
    std::uint32_t rgba{0};
    StringSlice theme_token{};

    bool operator==(const CompiledGradientStopDesc &) const = default;
};

struct CompiledGradientDesc {
    std::uint8_t kind{0};
    bool uses_theme_token{false};
    double angle_deg{90.0};
    IndexRange stops{};

    bool operator==(const CompiledGradientDesc &) const = default;
};

struct StructFieldDesc {
    StringSlice name{};
    ValueType type{ValueType::String};
    std::uint32_t nested_struct{kInvalidIndex};
};

struct StructLayoutDesc {
    StringSlice name{};
    IndexRange fields{};
};

struct SlotDesc {
    StringSlice name{};
    ValueType type{ValueType::String};
    std::uint32_t struct_layout{kInvalidIndex};
    bool is_local{false};
    ScalarValue initial_value{};
};

struct ActionParamDesc {
    StringSlice name{};
    ValueType type{ValueType::Number};
};

struct ActionDesc {
    StringSlice name{};
    IndexRange params{};
};

struct ActionCallDesc {
    std::uint32_t action_id{kInvalidIndex};
    IndexRange arg_exprs{};
};

enum class LocalMutationKind : std::uint8_t {
    Set = 0,
    Toggle = 1,
};

struct LocalMutationDesc {
    LocalMutationKind kind{LocalMutationKind::Set};
    std::uint32_t slot_id{kInvalidIndex};
    std::uint32_t value_expr{kInvalidIndex};
};

struct RegionDesc {
    StringSlice name{};
    std::uint32_t root_node{kInvalidIndex};
    RegionPhase phase{RegionPhase::Critical};
};

struct DynamicBinding {
    std::uint32_t node_index{kInvalidIndex};
    PropId prop{PropId::Visible};
    std::uint32_t expr_index{kInvalidIndex};
    ImpactFlags impact{ImpactFlags::FullLayout};
};

struct ConditionalDesc {
    std::uint32_t node_index{kInvalidIndex};
    std::uint32_t condition_expr{kInvalidIndex};
    IndexRange then_children{};
    IndexRange else_children{};
};

struct ModelQueryDesc {
    StringSlice name{};
    std::uint32_t model_index{kInvalidIndex};
    std::uint32_t source_query{kInvalidIndex};
    std::uint32_t where_expr{kInvalidIndex};
    std::uint32_t order_by_expr{kInvalidIndex};
    bool order_desc{false};
    IndexRange dep_slots{};
};

struct ModelPagerDesc {
    StringSlice name{};
    std::uint32_t model_index{kInvalidIndex};
    std::uint32_t source_query{kInvalidIndex};
    std::uint32_t page_expr{kInvalidIndex};
    std::uint32_t page_size_expr{kInvalidIndex};
    IndexRange dep_slots{};
};

struct ModelDesc {
    StringSlice alias{};
    StringSlice model_name{};
    std::uint32_t backing_slot_id{kInvalidIndex};
    std::uint32_t item_struct_layout{kInvalidIndex};
    std::uint32_t key_field_index{kInvalidIndex};
    IndexRange queries{};
    IndexRange pagers{};
};

struct KeyedListDesc {
    std::uint32_t node_index{kInvalidIndex};
    std::uint32_t source_slot{kInvalidIndex};
    std::uint32_t item_struct_layout{kInvalidIndex};
    std::uint32_t filter_expr{kInvalidIndex};
    std::uint32_t key_expr{kInvalidIndex};
    std::uint32_t template_root{kInvalidIndex};
    std::uint32_t max_items{1024};
    ListSourceKind source_kind{ListSourceKind::SlotList};
    std::uint32_t source_index{kInvalidIndex};
    std::uint32_t nested_parent_depth{0};
};

struct TemplateNode {
    ControlKind kind{ControlKind::Card};
    std::uint32_t parent{kInvalidIndex};
    std::uint32_t first_child{kInvalidIndex};
    std::uint32_t next_sibling{kInvalidIndex};
    std::uint32_t preset_id{kInvalidIndex};
    std::uint32_t chunk_id{kInvalidIndex};
    std::uint32_t control_flow_index{kInvalidIndex};
    std::uint32_t key_expr{kInvalidIndex};
    std::uint32_t shared_key_expr{kInvalidIndex};
    IndexRange static_props{};
    IndexRange dynamic_bindings{};
    IndexRange transitions{};
    StringSlice layout_motion{};
    LifecyclePoseDesc enter_pose{};
    LifecyclePoseDesc exit_pose{};
    IndexRange behaviors{};
    StringSlice ref_name{};
    Purity purity{Purity::PureStatic};
    bool fixed_size{false};
    bool has_backdrop{false};
    bool needs_presentation_scope{false};
};

struct SlotDepEdge {
    std::uint32_t slot_id{kInvalidIndex};
    std::uint32_t template_node{kInvalidIndex};
    std::uint32_t binding_index{kInvalidIndex};
    std::uint32_t chunk_id{kInvalidIndex};
    ImpactFlags impact{ImpactFlags::FullLayout};
};

struct ChunkDesc {
    std::uint32_t root_node{kInvalidIndex};
    std::uint32_t node_count{0};
    Purity purity{Purity::PureStatic};
    CacheEligibility cache_hint{CacheEligibility::None};
    std::uint16_t estimated_draws{0};
    bool has_backdrop{false};
    bool has_text_input{false};
    bool needs_presentation_scope{false};
};

struct SemanticNodeDesc {
    std::uint32_t template_node{kInvalidIndex};
    A11yRole role{A11yRole::None};
    StringSlice static_label{};
    std::uint32_t dynamic_label_expr{kInvalidIndex};
    std::uint32_t action_call_index{kInvalidIndex};
    std::uint32_t selected_expr{kInvalidIndex};
};

struct CompiledPackageIR {
    std::uint32_t magic{kPirMagic};
    std::uint32_t format_version{kPirFormatVersion};
    PackageKind kind{PackageKind::App};
    StringSlice app_name{};
    Sha256Digest content_digest{};
    std::uint32_t root_node{kInvalidIndex};

    std::vector<char> string_pool;
    std::vector<PropAssign> preset_props;
    std::vector<StateOverrideDesc> state_overrides;
    std::vector<TransitionDesc> transitions;
    std::vector<PresetDesc> presets;
    std::vector<AssetDesc> assets;
    std::vector<CompiledGradientStopDesc> gradient_stops;
    std::vector<CompiledGradientDesc> gradients;

    std::vector<ExprOp> expr_ops;
    std::vector<ExprSlice> exprs;

    std::vector<StructFieldDesc> struct_fields;
    std::vector<StructLayoutDesc> struct_layouts;
    std::vector<SlotDesc> slots;
    std::vector<ActionParamDesc> action_params;
    std::vector<ActionDesc> actions;
    std::vector<std::uint32_t> action_arg_exprs;
    std::vector<ActionCallDesc> action_calls;
    std::vector<LocalMutationDesc> local_mutations;

    std::vector<RegionDesc> regions;
    std::vector<TemplateNode> nodes;
    std::vector<PropAssign> static_props;
    std::vector<DynamicBinding> dyn_bindings;
    std::vector<ConditionalDesc> conditionals;
    std::vector<KeyedListDesc> keyed_lists;

    std::vector<SlotDepEdge> slot_deps;
    std::vector<ChunkDesc> chunks;
    std::vector<SemanticNodeDesc> semantic_nodes;

    std::vector<ReactiveOpDesc> reactive_ops;
    std::vector<double> reactive_params;
    std::vector<std::uint64_t> reactive_ref_keys;
    std::vector<ReactiveChannelDesc> reactive_channels;
    std::vector<ReactiveBindingDesc> reactive_bindings;
    std::vector<ReactiveWatchDesc> reactive_watches;
    std::vector<ReactiveBehaviorDesc> reactive_behaviors;

    std::vector<std::uint32_t> model_dep_slots;
    std::vector<ModelQueryDesc> model_queries;
    std::vector<ModelPagerDesc> model_pagers;
    std::vector<ModelDesc> models;

    std::string_view String(StringSlice slice) const noexcept;
};

struct IRSummary {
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
};

std::vector<std::uint8_t> EncodePackageIR(const CompiledPackageIR &ir);
CompiledPackageIR DecodePackageIR(std::span<const std::uint8_t> bytes);
IRSummary SummarizePackageIR(const CompiledPackageIR &ir);
std::string FormatDigestHex(const Sha256Digest &digest);

} // namespace prism::ir
