#include "service_p.hpp"

#include <iostream>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace prism::launcher {
namespace {

constexpr std::uint64_t kPresetPlaceholderTtlNs = 10000000000ULL;
constexpr std::size_t kMaxPresetTreeDepth = 16U;

struct PresetLeafLaunchSpec {
    std::uint32_t slot_id{0U};
    std::string app_id;
    std::uint32_t wm_capabilities{0U};
    bool hidden{false};
};

struct PrunedTopologyDraft {
    bool is_split{false};
    LayoutArrangement axis{LayoutArrangement::Horizontal};
    double ratio{0.5};
    std::uint32_t slot_id{0U};
    std::string app_id;
    std::unique_ptr<PrunedTopologyDraft> first;
    std::unique_ptr<PrunedTopologyDraft> second;
};

LayoutArrangement SplitAxisToArrangement(proto::presets::SplitAxis axis) noexcept
{
    return axis == proto::presets::SplitAxis::Vertical ? LayoutArrangement::Vertical
                                                       : LayoutArrangement::Horizontal;
}

std::unique_ptr<PrunedTopologyDraft>
BuildPrunedDraft(const std::vector<proto::presets::PresetNode> &nodes, std::uint32_t index,
                 const std::set<std::uint32_t> &valid_slots, std::size_t depth)
{
    if (index >= nodes.size() || depth > kMaxPresetTreeDepth) {
        return nullptr;
    }

    const auto &src = nodes[index];
    if (src.kind == proto::presets::PresetNodeKind::Leaf) {
        if (!valid_slots.contains(src.slot_id)) {
            return nullptr;
        }
        auto leaf = std::make_unique<PrunedTopologyDraft>();
        leaf->is_split = false;
        leaf->axis = LayoutArrangement::None;
        leaf->slot_id = src.slot_id;
        leaf->app_id = src.app_id;
        return leaf;
    }

    auto left = BuildPrunedDraft(nodes, src.first_child, valid_slots, depth + 1U);
    auto right = BuildPrunedDraft(nodes, src.second_child, valid_slots, depth + 1U);
    if (!left && !right) {
        return nullptr;
    }
    if (!left) {
        return right;
    }
    if (!right) {
        return left;
    }

    auto split = std::make_unique<PrunedTopologyDraft>();
    split->is_split = true;
    split->axis = SplitAxisToArrangement(src.axis);
    split->ratio = src.ratio;
    split->first = std::move(left);
    split->second = std::move(right);
    return split;
}

std::uint32_t FlattenDraft(const PrunedTopologyDraft &draft, std::vector<PresetTopologyNode> &out)
{
    const auto my_index = static_cast<std::uint32_t>(out.size());
    PresetTopologyNode node;
    node.is_split = draft.is_split;
    node.axis = draft.axis;
    node.ratio = draft.ratio;
    node.slot_id = draft.slot_id;
    node.app_id = draft.app_id;
    out.push_back(std::move(node));

    if (draft.is_split) {
        const std::uint32_t first_idx = FlattenDraft(*draft.first, out);
        const std::uint32_t second_idx = FlattenDraft(*draft.second, out);
        out[my_index].first_child = first_idx;
        out[my_index].second_child = second_idx;
    }
    return my_index;
}

std::string ChooseTargetWorkspaceName(const std::shared_ptr<const LayoutSnapshot> &snapshot)
{
    if (!snapshot || snapshot->workspaces.empty()) {
        return "1";
    }

    const LayoutWorkspace *active_ws = nullptr;
    std::set<std::string> used_names;
    for (const auto &ws : snapshot->workspaces) {
        used_names.insert(ws.name);
        if (ws.active) {
            active_ws = &ws;
        }
    }

    if (active_ws && active_ws->preset_id.empty()) {
        bool has_view = false;
        for (const auto &node : snapshot->nodes) {
            if (node.workspace == active_ws->id && node.kind == LayoutNodeKind::View) {
                has_view = true;
                break;
            }
        }
        if (!has_view) {
            return active_ws->name;
        }
    }

    for (std::size_t candidate = 1U; candidate <= kMaxLayoutWorkspaces; ++candidate) {
        std::string name = std::to_string(candidate);
        if (!used_names.contains(name)) {
            return name;
        }
    }
    return {};
}

bool QueueWorkspaceCommandForCaller(launch::Stream &control, std::uint64_t session,
                                    const Job &caller_job, const WorkspaceCommand &command)
{
    launch::ControlMessage message;
    message.type = launch::ControlType::WorkspaceCommand;
    message.permit.session = session;
    message.permit.request = caller_job.request.request;
    message.permit.instance = caller_job.instance;
    message.permit.pid = caller_job.state.Pid();
    message.permit.wm_capabilities = caller_job.wm_capabilities;
    message.workspace_command = command;
    return control.Queue(launch::EncodeControl(message));
}

} // namespace

void Service::Impl::ApplyWorkspacePreset(const Job &caller_job, std::string_view preset_id)
{
    if (shutting_down || !control || control->Closed() || control_failed || !session ||
        preset_id.empty()) {
        return;
    }

    const auto snapshot = layout_snapshot.Current();
    if (snapshot) {
        for (const auto &ws : snapshot->workspaces) {
            if (ws.preset_id != preset_id) {
                continue;
            }
            WorkspaceCommand switch_cmd;
            switch_cmd.op = WorkspaceCommandOp::SwitchWorkspace;
            switch_cmd.workspace_name = ws.name;
            if (!QueueWorkspaceCommandForCaller(*control, session, caller_job, switch_cmd)) {
                control_failed = true;
                return;
            }
            if (snapshot->overview_active) {
                WorkspaceCommand exit_cmd;
                exit_cmd.op = WorkspaceCommandOp::ExitOverview;
                if (!QueueWorkspaceCommandForCaller(*control, session, caller_job, exit_cmd)) {
                    control_failed = true;
                }
            }
            return;
        }
    }

    for (const auto &[id, job] : jobs) {
        (void)id;
        if (!job->alias && !job->state.Terminal() && !job->mapped &&
            job->target_preset_id == preset_id) {
            return;
        }
    }

    proto::presets::WorkspacePreset preset;
    if (!authority.GetPreset(preset_id, preset) || preset.nodes.empty()) {
        std::cerr << "launcher apply_preset skipped: preset not found id=" << preset_id
                  << std::endl;
        return;
    }

    std::vector<PresetLeafLaunchSpec> launch_specs;
    std::set<std::uint32_t> valid_slots;
    for (const auto &node : preset.nodes) {
        if (node.kind != proto::presets::PresetNodeKind::Leaf || node.slot_id == 0U ||
            node.app_id.empty()) {
            continue;
        }
        if (private_apps.contains(node.app_id)) {
            std::cerr << "launcher apply_preset skipped private app=" << node.app_id << std::endl;
            continue;
        }
        try {
            const auto package = launch::LoadRegisteredPackage(config.apps_root, node.app_id);
            if (package.manifest.hidden) {
                std::cerr << "launcher apply_preset skipped hidden app=" << node.app_id
                          << std::endl;
                continue;
            }
            const auto granted_caps = FilterCapabilitiesForPackage(package);
            PresetLeafLaunchSpec spec;
            spec.slot_id = node.slot_id;
            spec.app_id = node.app_id;
            spec.wm_capabilities = ResolveWmCapabilities(granted_caps);
            spec.hidden = false;
            if (valid_slots.insert(spec.slot_id).second) {
                launch_specs.push_back(std::move(spec));
            }
        } catch (const std::exception &err) {
            std::cerr << "launcher apply_preset skipped unavailable app=" << node.app_id
                      << " detail=" << err.what() << std::endl;
        }
    }

    if (launch_specs.empty()) {
        std::cerr << "launcher apply_preset aborted: no launchable apps in preset=" << preset.id
                  << std::endl;
        return;
    }

    unsigned waiting = 0U;
    for (const auto &[id, job] : jobs) {
        (void)id;
        if (!job->alias && !job->state.Terminal() && !job->state.Pid()) {
            ++waiting;
        }
    }
    if (jobs.size() + launch_specs.size() > 4096U || waiting + launch_specs.size() > 64U) {
        std::cerr << "launcher apply_preset rejected: launch queue full for preset=" << preset.id
                  << std::endl;
        return;
    }

    const std::string target_workspace = ChooseTargetWorkspaceName(snapshot);
    if (target_workspace.empty()) {
        std::cerr << "launcher apply_preset rejected: workspace limit reached for preset="
                  << preset.id << std::endl;
        return;
    }

    const auto draft = BuildPrunedDraft(preset.nodes, 0U, valid_slots, 0U);
    if (!draft) {
        return;
    }

    ApplyPresetTopology topology;
    topology.workspace_name = target_workspace;
    topology.preset_id = preset.id;
    topology.expires_ns = detail::Now() + kPresetPlaceholderTtlNs;
    (void)FlattenDraft(*draft, topology.nodes);

    try {
        ValidateApplyPresetTopology(topology);
    } catch (const std::exception &err) {
        std::cerr << "launcher apply_preset rejected invalid topology preset=" << preset.id
                  << " detail=" << err.what() << std::endl;
        return;
    }

    std::set<std::uint32_t> topology_slots;
    for (const auto &node : topology.nodes) {
        if (!node.is_split) {
            topology_slots.insert(node.slot_id);
        }
    }

    launch::ControlMessage apply_msg;
    apply_msg.type = launch::ControlType::ApplyPresetTopology;
    apply_msg.permit.session = session;
    apply_msg.preset_topology = std::move(topology);
    if (!control->Queue(launch::EncodeControl(apply_msg))) {
        control_failed = true;
        return;
    }

    for (const auto &spec : launch_specs) {
        if (!topology_slots.contains(spec.slot_id)) {
            continue;
        }
        LaunchRequest launch_req{{}, spec.app_id, LaunchMode::NewInstance};
        (void)EnqueueLaunchJob(std::move(launch_req), Owner{}, 0U, spec.wm_capabilities,
                               spec.hidden, target_workspace, spec.slot_id, preset.id);
    }
}

void Service::Impl::LaunchAppIntoSlot(std::string_view workspace_name, std::uint32_t slot_id,
                                      std::string_view app_id)
{
    if (shutting_down || slot_id == 0U || app_id.empty()) {
        return;
    }
    if (private_apps.contains(std::string(app_id))) {
        return;
    }

    std::string target_ws(workspace_name);
    if (target_ws.empty()) {
        if (const auto snapshot = layout_snapshot.Current()) {
            for (const auto &ws : snapshot->workspaces) {
                if (ws.active) {
                    target_ws = ws.name;
                    break;
                }
            }
        }
    }
    if (target_ws.empty()) {
        return;
    }

    try {
        const auto package = launch::LoadRegisteredPackage(config.apps_root, app_id);
        if (package.manifest.hidden) {
            return;
        }
        const auto granted_caps = FilterCapabilitiesForPackage(package);
        const std::uint32_t wm_caps = ResolveWmCapabilities(granted_caps);
        LaunchRequest launch_req{{}, std::string(app_id), LaunchMode::NewInstance};
        (void)EnqueueLaunchJob(std::move(launch_req), Owner{}, 0U, wm_caps, false, target_ws,
                               slot_id, {});
    } catch (const std::exception &err) {
        std::cerr << "launcher launch_into_slot skipped app=" << app_id << " detail=" << err.what()
                  << std::endl;
    }
}

} // namespace prism::launcher
