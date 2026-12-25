#pragma once

#include "prism/contracts/layout_snapshot.hpp"
#include <span>

namespace prism::contracts {

inline constexpr std::uint16_t kLayoutControlVersion = 1;
inline constexpr std::size_t kLayoutControlPayload = 118;
inline constexpr std::size_t kLayoutControlResultPayload = 77;
inline constexpr std::size_t kMaxLayoutStatePayload = kMaxLayoutSnapshotPayload + 11;
inline constexpr double kMaxLayoutControlCoordinate = 1000000.0;

enum class LayoutControlPhase : std::uint8_t { Begin, Update, End, Cancel };
enum class LayoutControlOperation : std::uint8_t { GroupGesture };
enum class LayoutControlIntent : std::uint8_t {
    None,
    EnterImmersive,
    ExitImmersive,
};
enum class LayoutInputKind : std::uint8_t { Pointer, Touch };
enum class LayoutControlStatus : std::uint8_t { Began, Updated, Ended, Cancelled, Rejected };
enum class LayoutControlError : std::uint8_t {
    None,
    Unauthorized,
    StaleSession,
    StaleTarget,
    StaleLayout,
    InvalidInput,
    Busy,
    InvalidSequence,
    UnknownSession,
    Unsupported,
    Expired,
    Disconnected
};

struct LayoutControlTarget {
    std::uint64_t wm_session{}, output{}, workspace{}, root{}, boundary{};
    std::uint64_t topology_revision{}, layout_revision{};
    bool operator==(const LayoutControlTarget &) const = default;
};

struct LayoutInputProof {
    LayoutInputKind kind{LayoutInputKind::Pointer};
    std::uint32_t serial{};
    std::int32_t contact{};
    bool operator==(const LayoutInputProof &) const = default;
};

struct LayoutControlRequest {
    std::uint64_t request{}, gesture{}, session{}, sequence{};
    LayoutControlPhase phase{LayoutControlPhase::Begin};
    LayoutControlOperation operation{LayoutControlOperation::GroupGesture};
    LayoutControlIntent intent{LayoutControlIntent::None};
    LayoutControlTarget target;
    LayoutInputProof input;
    // Window-local logical coordinates; not a trusted WM pointer position.
    LogicalPoint position;
    bool operator==(const LayoutControlRequest &) const = default;
};

struct LayoutControlResult {
    std::uint64_t request{}, gesture{}, session{}, sequence{};
    LayoutControlStatus status{LayoutControlStatus::Rejected};
    LayoutControlError error{LayoutControlError::None};
    std::uint64_t revision{}, topology_revision{}, layout_revision{};
    LogicalPoint position;
    // Only a successful terminal intent reports applied; this is not presentation.
    bool applied{};
    bool operator==(const LayoutControlResult &) const = default;
};

struct LayoutSubscription {
    std::uint64_t request{};
    bool enabled{true};
    bool operator==(const LayoutSubscription &) const = default;
};
enum class LayoutStateStatus : std::uint8_t { Current, Denied, Disconnected };

struct LayoutStateEvent {
    std::uint64_t subscription{};
    LayoutStateStatus status{LayoutStateStatus::Current};
    LayoutSnapshot snapshot;
    bool operator==(const LayoutStateEvent &) const = default;
};

inline constexpr std::size_t kMinWorkspaceCommandPayload = 51;
inline constexpr std::size_t kMaxWorkspaceCommandPayload = 320;
inline constexpr std::size_t kMaxPresetTopologyNodes = 23;
inline constexpr std::size_t kMaxApplyPresetTopologyPayload = 4096;

enum class WorkspaceCommandOp : std::uint8_t {
    ToggleOverview = 1,
    EnterOverview = 2,
    ExitOverview = 3,
    SwitchWorkspace = 4,
    SwitchRelative = 5,
    CreateWorkspace = 6,
    RemoveWorkspace = 7,
    FocusNode = 8,
    ApplyPreset = 9,
    SetWorkspacePresetId = 10,
    MinimizeNode = 11,
    RestoreNode = 12,
    ToggleFullscreenNode = 13,
    CloseNode = 14,
    ApplyTemplateSlot = 15,
    FlipAxis = 16,
    EqualizeWorkspace = 17,
    DismissPlaceholder = 18,
    DismissLayoutPopover = 19,
    SetWindowAnchor = 20,
    LaunchIntoSlot = 21
};

struct WorkspaceCommand {
    WorkspaceCommandOp op{WorkspaceCommandOp::ToggleOverview};
    std::int32_t delta{};
    std::uint64_t node_id{};
    std::string workspace_name;
    std::string preset_id;
    LogicalRect anchor_rect{};
    bool operator==(const WorkspaceCommand &) const = default;
};

struct PresetTopologyNode {
    bool is_split{};
    LayoutArrangement axis{LayoutArrangement::Horizontal};
    double ratio{0.5};
    std::uint32_t first_child{};
    std::uint32_t second_child{};
    std::uint32_t slot_id{};
    std::string app_id;
    bool operator==(const PresetTopologyNode &) const = default;
};

struct ApplyPresetTopology {
    std::string workspace_name;
    std::string preset_id;
    std::uint64_t expires_ns{};
    std::vector<PresetTopologyNode> nodes;
    bool operator==(const ApplyPresetTopology &) const = default;
};

bool AllowsLayoutIntent(LayoutControlOperation, LayoutControlIntent);
void ValidateLayoutControl(const LayoutControlRequest &);
std::vector<std::uint8_t> EncodeLayoutControl(const LayoutControlRequest &);
LayoutControlRequest DecodeLayoutControl(std::span<const std::uint8_t>);
std::vector<std::uint8_t> EncodeLayoutControlResult(const LayoutControlResult &);
LayoutControlResult DecodeLayoutControlResult(std::span<const std::uint8_t>);
std::vector<std::uint8_t> EncodeLayoutSubscription(const LayoutSubscription &);
LayoutSubscription DecodeLayoutSubscription(std::span<const std::uint8_t>);
std::vector<std::uint8_t> EncodeLayoutState(const LayoutStateEvent &);
LayoutStateEvent DecodeLayoutState(std::span<const std::uint8_t>);
void ValidateWorkspaceCommand(const WorkspaceCommand &);
std::vector<std::uint8_t> EncodeWorkspaceCommand(const WorkspaceCommand &);
WorkspaceCommand DecodeWorkspaceCommand(std::span<const std::uint8_t>);
void ValidateApplyPresetTopology(const ApplyPresetTopology &);
std::vector<std::uint8_t> EncodeApplyPresetTopology(const ApplyPresetTopology &);
ApplyPresetTopology DecodeApplyPresetTopology(std::span<const std::uint8_t>);

} // namespace prism::contracts
