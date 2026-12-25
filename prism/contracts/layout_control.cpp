#include "prism/contracts/layout_control.hpp"
#include <bit>
#include <cmath>
#include <set>
#include <stdexcept>

namespace prism::contracts {
namespace {
void Require(bool valid)
{
    if (!valid) {
        throw std::invalid_argument("Invalid layout control payload");
    }
}

struct Writer {
    std::vector<std::uint8_t> bytes;

    void U(std::uint64_t value, unsigned size)
    {
        for (unsigned i = size; i; --i) {
            bytes.push_back(value >> ((i - 1) * 8));
        }
    }

    void Point(LogicalPoint point)
    {
        U(std::bit_cast<std::uint64_t>(point.x), 8);
        U(std::bit_cast<std::uint64_t>(point.y), 8);
    }

    void Number(double value)
    {
        U(std::bit_cast<std::uint64_t>(value), 8);
    }

    void Text(const std::string &text)
    {
        U(text.size(), 2);
        bytes.insert(bytes.end(), text.begin(), text.end());
    }
};

struct Reader {
    std::span<const std::uint8_t> bytes;
    std::size_t at{};

    std::uint64_t U(unsigned size)
    {
        Require(size <= bytes.size() - at);
        std::uint64_t result{};
        while (size--) {
            result = (result << 8) | bytes[at++];
        }
        return result;
    }

    LogicalPoint Point()
    {
        return {std::bit_cast<double>(U(8)), std::bit_cast<double>(U(8))};
    }

    bool Flag()
    {
        const auto value = U(1);
        Require(value <= 1);
        return value;
    }

    double Number()
    {
        return std::bit_cast<double>(U(8));
    }

    std::string Text(std::size_t max_len)
    {
        const auto len = static_cast<std::size_t>(U(2));
        Require(len <= max_len && len <= bytes.size() - at);
        std::string result(reinterpret_cast<const char *>(bytes.data() + at), len);
        at += len;
        return result;
    }
};

void ValidatePoint(LogicalPoint point)
{
    Require(std::isfinite(point.x) && std::isfinite(point.y) &&
            std::abs(point.x) <= kMaxLayoutControlCoordinate &&
            std::abs(point.y) <= kMaxLayoutControlCoordinate);
}

void ValidateResult(const LayoutControlResult &result)
{
    Require(result.request && result.gesture && result.sequence);
    Require(static_cast<unsigned>(result.status) <=
                static_cast<unsigned>(LayoutControlStatus::Rejected) &&
            static_cast<unsigned>(result.error) <=
                static_cast<unsigned>(LayoutControlError::Disconnected));
    if (result.status == LayoutControlStatus::Began ||
        result.status == LayoutControlStatus::Updated ||
        result.status == LayoutControlStatus::Ended) {
        Require(result.session && result.error == LayoutControlError::None);
    }
    if (result.status == LayoutControlStatus::Rejected) {
        Require(result.error != LayoutControlError::None);
    }
    Require(!result.applied || result.status == LayoutControlStatus::Ended);
    ValidatePoint(result.position);
}

void WriteTarget(Writer &writer, const LayoutControlTarget &target)
{
    writer.U(target.wm_session, 8);
    writer.U(target.output, 8);
    writer.U(target.workspace, 8);
    writer.U(target.root, 8);
    writer.U(target.boundary, 8);
    writer.U(target.topology_revision, 8);
    writer.U(target.layout_revision, 8);
}

LayoutControlTarget ReadTarget(Reader &reader)
{
    return {reader.U(8), reader.U(8), reader.U(8), reader.U(8),
            reader.U(8), reader.U(8), reader.U(8)};
}

void ValidateTopologySubtree(const std::vector<PresetTopologyNode> &nodes, std::uint32_t index,
                             std::vector<bool> &visited, std::set<std::uint32_t> &slot_ids)
{
    Require(index < nodes.size() && !visited[index]);
    visited[index] = true;

    const auto &node = nodes[index];
    if (node.is_split) {
        Require(node.axis == LayoutArrangement::Horizontal ||
                node.axis == LayoutArrangement::Vertical);
        Require(std::isfinite(node.ratio) && node.ratio >= 0.15 && node.ratio <= 0.85);
        Require(node.first_child < nodes.size() && node.second_child < nodes.size() &&
                node.first_child != node.second_child);
        Require(node.slot_id == 0 && node.app_id.empty());
        ValidateTopologySubtree(nodes, node.first_child, visited, slot_ids);
        ValidateTopologySubtree(nodes, node.second_child, visited, slot_ids);
    } else {
        Require(node.slot_id != 0 && slot_ids.insert(node.slot_id).second);
        Require(!node.app_id.empty() && node.app_id.size() <= 128);
        Require(node.first_child == 0 && node.second_child == 0);
    }
}
} // namespace

bool AllowsLayoutIntent(LayoutControlOperation operation, LayoutControlIntent intent)
{
    if (intent == LayoutControlIntent::None) {
        return true;
    }
    if (operation == LayoutControlOperation::GroupGesture) {
        return intent == LayoutControlIntent::EnterImmersive ||
               intent == LayoutControlIntent::ExitImmersive;
    }
    return false;
}

void ValidateLayoutControl(const LayoutControlRequest &request)
{
    Require(request.request && request.gesture && request.sequence);
    Require(
        static_cast<unsigned>(request.phase) <= static_cast<unsigned>(LayoutControlPhase::Cancel) &&
        request.operation == LayoutControlOperation::GroupGesture &&
        static_cast<unsigned>(request.intent) <=
            static_cast<unsigned>(LayoutControlIntent::ExitImmersive) &&
        static_cast<unsigned>(request.input.kind) <= static_cast<unsigned>(LayoutInputKind::Touch));
    if (request.phase == LayoutControlPhase::Begin) {
        Require(!request.session && request.sequence == 1);
    } else {
        Require(request.session && request.sequence > 1);
    }
    if (request.phase != LayoutControlPhase::End) {
        Require(request.intent == LayoutControlIntent::None);
    }

    const auto &target = request.target;
    Require(target.wm_session && target.output && target.workspace && target.root &&
            !target.boundary && target.topology_revision && target.layout_revision);
    Require(AllowsLayoutIntent(request.operation, request.intent));
    Require(request.input.contact >= 0 &&
            (request.input.kind == LayoutInputKind::Touch || request.input.contact == 0));
    ValidatePoint(request.position);
}

std::vector<std::uint8_t> EncodeLayoutControl(const LayoutControlRequest &request)
{
    ValidateLayoutControl(request);

    Writer writer;
    writer.U(kLayoutControlVersion, 2);
    writer.U(request.request, 8);
    writer.U(request.gesture, 8);
    writer.U(request.session, 8);
    writer.U(request.sequence, 8);
    writer.U(static_cast<unsigned>(request.phase), 1);
    writer.U(static_cast<unsigned>(request.operation), 1);
    writer.U(static_cast<unsigned>(request.intent), 1);
    WriteTarget(writer, request.target);
    writer.U(static_cast<unsigned>(request.input.kind), 1);
    writer.U(request.input.serial, 4);
    writer.U(static_cast<std::uint32_t>(request.input.contact), 4);
    writer.Point(request.position);
    return std::move(writer.bytes);
}

LayoutControlRequest DecodeLayoutControl(std::span<const std::uint8_t> bytes)
{
    Require(bytes.size() == kLayoutControlPayload);
    Reader reader{bytes};
    Require(reader.U(2) == kLayoutControlVersion);

    LayoutControlRequest request;
    request.request = reader.U(8);
    request.gesture = reader.U(8);
    request.session = reader.U(8);
    request.sequence = reader.U(8);
    request.phase = static_cast<LayoutControlPhase>(reader.U(1));
    request.operation = static_cast<LayoutControlOperation>(reader.U(1));
    request.intent = static_cast<LayoutControlIntent>(reader.U(1));
    request.target = ReadTarget(reader);
    request.input.kind = static_cast<LayoutInputKind>(reader.U(1));
    request.input.serial = reader.U(4);
    request.input.contact = std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(reader.U(4)));
    request.position = reader.Point();
    ValidateLayoutControl(request);
    return request;
}

std::vector<std::uint8_t> EncodeLayoutControlResult(const LayoutControlResult &result)
{
    ValidateResult(result);

    Writer writer;
    writer.U(kLayoutControlVersion, 2);
    writer.U(result.request, 8);
    writer.U(result.gesture, 8);
    writer.U(result.session, 8);
    writer.U(result.sequence, 8);
    writer.U(static_cast<unsigned>(result.status), 1);
    writer.U(static_cast<unsigned>(result.error), 1);
    writer.U(result.revision, 8);
    writer.U(result.topology_revision, 8);
    writer.U(result.layout_revision, 8);
    writer.Point(result.position);
    writer.U(result.applied, 1);
    return std::move(writer.bytes);
}

LayoutControlResult DecodeLayoutControlResult(std::span<const std::uint8_t> bytes)
{
    Require(bytes.size() == kLayoutControlResultPayload);
    Reader reader{bytes};
    Require(reader.U(2) == kLayoutControlVersion);

    LayoutControlResult result;
    result.request = reader.U(8);
    result.gesture = reader.U(8);
    result.session = reader.U(8);
    result.sequence = reader.U(8);
    result.status = static_cast<LayoutControlStatus>(reader.U(1));
    result.error = static_cast<LayoutControlError>(reader.U(1));
    result.revision = reader.U(8);
    result.topology_revision = reader.U(8);
    result.layout_revision = reader.U(8);
    result.position = reader.Point();
    result.applied = reader.Flag();
    ValidateResult(result);
    return result;
}

std::vector<std::uint8_t> EncodeLayoutSubscription(const LayoutSubscription &subscription)
{
    Require(subscription.request);
    Writer writer;
    writer.U(kLayoutControlVersion, 2);
    writer.U(subscription.request, 8);
    writer.U(subscription.enabled, 1);
    return std::move(writer.bytes);
}

LayoutSubscription DecodeLayoutSubscription(std::span<const std::uint8_t> bytes)
{
    Require(bytes.size() == 11);
    Reader reader{bytes};
    Require(reader.U(2) == kLayoutControlVersion);
    LayoutSubscription result{reader.U(8), reader.Flag()};
    Require(result.request);
    return result;
}

std::vector<std::uint8_t> EncodeLayoutState(const LayoutStateEvent &event)
{
    Require(event.subscription && static_cast<unsigned>(event.status) <=
                                      static_cast<unsigned>(LayoutStateStatus::Disconnected));
    Writer writer;
    writer.U(kLayoutControlVersion, 2);
    writer.U(event.subscription, 8);
    writer.U(static_cast<unsigned>(event.status), 1);
    if (event.status == LayoutStateStatus::Current) {
        const auto snapshot = EncodeLayoutSnapshot(event.snapshot);
        writer.bytes.insert(writer.bytes.end(), snapshot.begin(), snapshot.end());
    } else {
        Require(event.snapshot == LayoutSnapshot{});
    }
    return std::move(writer.bytes);
}

LayoutStateEvent DecodeLayoutState(std::span<const std::uint8_t> bytes)
{
    Require(bytes.size() >= 11 && bytes.size() <= kMaxLayoutStatePayload);
    Reader reader{bytes};
    Require(reader.U(2) == kLayoutControlVersion);
    LayoutStateEvent result;
    result.subscription = reader.U(8);
    result.status = static_cast<LayoutStateStatus>(reader.U(1));
    Require(result.subscription && static_cast<unsigned>(result.status) <=
                                       static_cast<unsigned>(LayoutStateStatus::Disconnected));
    if (result.status == LayoutStateStatus::Current) {
        result.snapshot = DecodeLayoutSnapshot(bytes.subspan(reader.at));
    } else {
        Require(reader.at == bytes.size());
    }
    return result;
}

void ValidateWorkspaceCommand(const WorkspaceCommand &command)
{
    const auto op = static_cast<unsigned>(command.op);
    Require(op >= static_cast<unsigned>(WorkspaceCommandOp::ToggleOverview) &&
            op <= static_cast<unsigned>(WorkspaceCommandOp::LaunchIntoSlot));
    Require(command.workspace_name.size() <= 128);
    Require(command.preset_id.size() <= 64);
    Require(std::isfinite(command.anchor_rect.x) && std::isfinite(command.anchor_rect.y) &&
            std::isfinite(command.anchor_rect.width) && std::isfinite(command.anchor_rect.height) &&
            command.anchor_rect.width >= 0.0 && command.anchor_rect.height >= 0.0);
    if (command.op == WorkspaceCommandOp::SwitchWorkspace ||
        command.op == WorkspaceCommandOp::RemoveWorkspace ||
        command.op == WorkspaceCommandOp::SetWorkspacePresetId) {
        Require(!command.workspace_name.empty());
    } else if (command.op == WorkspaceCommandOp::SwitchRelative) {
        Require(command.delta == -1 || command.delta == 1);
    } else if (command.op == WorkspaceCommandOp::FocusNode ||
               command.op == WorkspaceCommandOp::MinimizeNode ||
               command.op == WorkspaceCommandOp::RestoreNode ||
               command.op == WorkspaceCommandOp::ToggleFullscreenNode ||
               command.op == WorkspaceCommandOp::CloseNode ||
               command.op == WorkspaceCommandOp::SetWindowAnchor) {
        Require(command.node_id != 0);
    } else if (command.op == WorkspaceCommandOp::ApplyPreset) {
        Require(!command.preset_id.empty());
    } else if (command.op == WorkspaceCommandOp::ApplyTemplateSlot) {
        Require(command.node_id != 0 && !command.preset_id.empty() && command.delta >= 0);
    } else if (command.op == WorkspaceCommandOp::DismissPlaceholder) {
        Require(command.delta > 0);
    } else if (command.op == WorkspaceCommandOp::LaunchIntoSlot) {
        Require(command.delta > 0 && !command.preset_id.empty());
    }
}

std::vector<std::uint8_t> EncodeWorkspaceCommand(const WorkspaceCommand &command)
{
    ValidateWorkspaceCommand(command);
    Writer writer;
    writer.U(kLayoutControlVersion, 2);
    writer.U(static_cast<unsigned>(command.op), 1);
    writer.U(static_cast<std::uint32_t>(command.delta), 4);
    writer.U(command.node_id, 8);
    writer.Text(command.workspace_name);
    writer.Text(command.preset_id);
    writer.Number(command.anchor_rect.x);
    writer.Number(command.anchor_rect.y);
    writer.Number(command.anchor_rect.width);
    writer.Number(command.anchor_rect.height);
    Require(writer.bytes.size() <= kMaxWorkspaceCommandPayload);
    return std::move(writer.bytes);
}

WorkspaceCommand DecodeWorkspaceCommand(std::span<const std::uint8_t> bytes)
{
    Require(bytes.size() >= kMinWorkspaceCommandPayload &&
            bytes.size() <= kMaxWorkspaceCommandPayload);
    Reader reader{bytes};
    Require(reader.U(2) == kLayoutControlVersion);
    WorkspaceCommand command;
    command.op = static_cast<WorkspaceCommandOp>(reader.U(1));
    command.delta = static_cast<std::int32_t>(reader.U(4));
    command.node_id = reader.U(8);
    command.workspace_name = reader.Text(128);
    command.preset_id = reader.Text(64);
    command.anchor_rect.x = reader.Number();
    command.anchor_rect.y = reader.Number();
    command.anchor_rect.width = reader.Number();
    command.anchor_rect.height = reader.Number();
    Require(reader.at == bytes.size());
    ValidateWorkspaceCommand(command);
    return command;
}

void ValidateApplyPresetTopology(const ApplyPresetTopology &topology)
{
    Require(!topology.workspace_name.empty() && topology.workspace_name.size() <= 128);
    Require(!topology.preset_id.empty() && topology.preset_id.size() <= 64);
    Require(topology.expires_ns != 0);
    Require(!topology.nodes.empty() && topology.nodes.size() <= kMaxPresetTopologyNodes);

    std::vector<bool> visited(topology.nodes.size(), false);
    std::set<std::uint32_t> slot_ids;
    ValidateTopologySubtree(topology.nodes, 0, visited, slot_ids);
    for (const bool seen : visited) {
        Require(seen);
    }
    Require(!slot_ids.empty());
}

std::vector<std::uint8_t> EncodeApplyPresetTopology(const ApplyPresetTopology &topology)
{
    ValidateApplyPresetTopology(topology);

    Writer writer;
    writer.U(kLayoutControlVersion, 2);
    writer.Text(topology.workspace_name);
    writer.Text(topology.preset_id);
    writer.U(topology.expires_ns, 8);
    writer.U(topology.nodes.size(), 2);
    for (const auto &node : topology.nodes) {
        writer.U(node.is_split, 1);
        writer.U(static_cast<unsigned>(node.axis), 1);
        writer.Number(node.ratio);
        writer.U(node.first_child, 4);
        writer.U(node.second_child, 4);
        writer.U(node.slot_id, 4);
        writer.Text(node.app_id);
    }

    Require(writer.bytes.size() <= kMaxApplyPresetTopologyPayload);
    return std::move(writer.bytes);
}

ApplyPresetTopology DecodeApplyPresetTopology(std::span<const std::uint8_t> bytes)
{
    Require(bytes.size() >= 16 && bytes.size() <= kMaxApplyPresetTopologyPayload);
    Reader reader{bytes};
    Require(reader.U(2) == kLayoutControlVersion);

    ApplyPresetTopology topology;
    topology.workspace_name = reader.Text(128);
    topology.preset_id = reader.Text(64);
    topology.expires_ns = reader.U(8);
    const auto count = static_cast<std::size_t>(reader.U(2));
    Require(count >= 1 && count <= kMaxPresetTopologyNodes);
    topology.nodes.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        PresetTopologyNode node;
        node.is_split = reader.Flag();
        node.axis = static_cast<LayoutArrangement>(reader.U(1));
        node.ratio = reader.Number();
        node.first_child = static_cast<std::uint32_t>(reader.U(4));
        node.second_child = static_cast<std::uint32_t>(reader.U(4));
        node.slot_id = static_cast<std::uint32_t>(reader.U(4));
        node.app_id = reader.Text(128);
        topology.nodes.push_back(std::move(node));
    }

    Require(reader.at == bytes.size());
    ValidateApplyPresetTopology(topology);
    return topology;
}
} // namespace prism::contracts
