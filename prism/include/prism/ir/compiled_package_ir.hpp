#pragma once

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

enum class RegionPhase : std::uint8_t {
    Critical = 0,
    Deferred = 1,
};

enum class ValueType : std::uint8_t {
    Void = 0,
    String = 1,
    Number = 2,
    Bool = 3,
    Color = 4,
    Icon = 5,
    Asset = 6,
    ActionRef = 7,
    Enum = 8,
    Struct = 9,
    List = 10,
};

enum class ControlKind : std::uint8_t {
    Card = 0,
    VStack,
    HStack,
    Grid,
    Text,
    Image,
    Icon,
    IconButton,
    Progress,
    Toggle,
    Checkbox,
    RadioGroup,
    Radio,
    SegmentGroup,
    Segment,
    Slider,
    Separator,
    InteractionTarget,
    Visual,
    TextField,
    TextArea,
    ScrollView,
    Popup,
    Menu,
    MenuItem,
    MenuBack,
    Tooltip,
    VideoSurface,
    Slot,
    Conditional,
    KeyedList,
    Count,
};

enum class PropId : std::uint16_t {
    Width = 0,
    Height,
    X,
    Y,
    Flex,
    Spacing,
    Padding,
    PaddingX,
    PaddingY,
    Inset,
    Columns,
    RowHeight,
    CornerRadius,
    Clip,
    Align,
    Justify,
    Anchor,
    Overflow,
    Background,
    Foreground,
    BorderWidth,
    BorderColor,
    ShadowBlur,
    ShadowX,
    ShadowY,
    ShadowSpread,
    ShadowStyle,
    ShadowColor,
    InnerShadowBlur,
    InnerShadowY,
    InnerShadowColor,
    BackdropBlur,
    Material,
    InputShape,
    Font,
    LineHeight,
    Text,
    Placeholder,
    PlaceholderColor,
    Icon,
    Source,
    ImageFit,
    Value,
    Checked,
    Visible,
    Enabled,
    SelectedKey,
    OptionKey,
    Minimum,
    Maximum,
    Step,
    SliderPart,
    ScrollSpeed,
    ScrollPart,
    Opacity,
    TranslateX,
    TranslateY,
    ScaleX,
    ScaleY,
    OriginX,
    OriginY,
    Action,
    OnEdit,
    Tooltip,
    TooltipDelayMs,
    PopupFor,
    GestureAction,
    GestureThreshold,
    SlotTarget,
    A11yRole,
    A11yLabel,
    A11yValue,
    A11ySelected,
    A11yExpose,
    StreamId,
    OnChange,
    OnCommit,
    OnHover,
    Count,
};

enum class StateTrigger : std::uint8_t {
    Hovered = 0,
    Pressed,
    Focused,
    FocusVisible,
    Dragging,
    Selected,
    Disabled,
    Count,
};

enum class A11yRole : std::uint8_t {
    None = 0,
    Window,
    Toolbar,
    Button,
    Tab,
    Textbox,
    List,
    ListItem,
    Toggle,
    Slider,
    Status,
    Dialog,
    Menu,
    MenuItem,
    Heading,
    Count,
};

enum class Purity : std::uint8_t {
    PureStatic = 0,
    ThemeOnly = 1,
    InteractiveOnly = 2,
    Dynamic = 3,
};

enum class ImpactFlags : std::uint8_t {
    None = 0,
    PaintOnly = 1U << 0U,
    LocalLayout = 1U << 1U,
    FullLayout = 1U << 2U,
    InputGeometry = 1U << 3U,
    SemanticOnly = 1U << 4U,
};

constexpr ImpactFlags operator|(ImpactFlags lhs, ImpactFlags rhs) noexcept
{
    return static_cast<ImpactFlags>(static_cast<std::uint8_t>(lhs) |
                                    static_cast<std::uint8_t>(rhs));
}

constexpr ImpactFlags operator&(ImpactFlags lhs, ImpactFlags rhs) noexcept
{
    return static_cast<ImpactFlags>(static_cast<std::uint8_t>(lhs) &
                                    static_cast<std::uint8_t>(rhs));
}

constexpr bool HasImpact(ImpactFlags value, ImpactFlags flag) noexcept
{
    return (static_cast<std::uint8_t>(value) & static_cast<std::uint8_t>(flag)) != 0U;
}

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
    Select,
    ToString,
    Concat,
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

struct PresetDesc {
    StringSlice name{};
    IndexRange base_props{};
    IndexRange state_overrides{};
    IndexRange transitions{};
    FocusRingDesc focus_ring{};
};

struct AssetDesc {
    StringSlice logical_path{};
    StringSlice resolved_relative_path{};
    Sha256Digest content_digest{};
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

struct KeyedListDesc {
    std::uint32_t node_index{kInvalidIndex};
    std::uint32_t source_slot{kInvalidIndex};
    std::uint32_t item_struct_layout{kInvalidIndex};
    std::uint32_t filter_expr{kInvalidIndex};
    std::uint32_t key_expr{kInvalidIndex};
    std::uint32_t template_root{kInvalidIndex};
    std::uint32_t max_items{1024};
};

struct TemplateNode {
    ControlKind kind{ControlKind::Card};
    std::uint32_t parent{kInvalidIndex};
    std::uint32_t first_child{kInvalidIndex};
    std::uint32_t next_sibling{kInvalidIndex};
    std::uint32_t preset_id{kInvalidIndex};
    std::uint32_t chunk_id{kInvalidIndex};
    std::uint32_t control_flow_index{kInvalidIndex};
    IndexRange static_props{};
    IndexRange dynamic_bindings{};
    IndexRange transitions{};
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
};

std::vector<std::uint8_t> EncodePackageIR(const CompiledPackageIR &ir);
CompiledPackageIR DecodePackageIR(std::span<const std::uint8_t> bytes);
IRSummary SummarizePackageIR(const CompiledPackageIR &ir);
std::string FormatDigestHex(const Sha256Digest &digest);

} // namespace prism::ir
