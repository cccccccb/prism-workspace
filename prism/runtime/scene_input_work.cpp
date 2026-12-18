#include "scene_input_work_p.hpp"
#include "scene_p.hpp"

#include <array>
#include <limits>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace prism::runtime {
static auto InputSnapshotNodeFields(const InputSnapshotNode &node)
{
    return std::tie(node.id, node.parent, node.bounds, node.radius, node.contour,
                    node.scroll_offset, node.slider_track, node.clip, node.visible, node.enabled,
                    node.interactive, node.action, node.gesture);
}

static bool SnapshotVisible(const SceneSnapshot &snapshot, contracts::NodeId id)
{
    for (contracts::NodeId current = id; current;) {
        const auto &item = snapshot.Get(current);
        if (!item.style.visible) {
            return false;
        }
        current = item.parent;
    }
    return true;
}

class InputSnapshotWorkflow {
public:
    explicit InputSnapshotWorkflow(Scene::InputSnapshotWork &work) noexcept : work_(work)
    {
    }

    bool Advance(std::size_t budget, std::chrono::steady_clock::time_point deadline)
    {
        static constexpr std::array<PhaseHandler, static_cast<std::size_t>(Phase::Done)> kHandlers =
            {
                &InputSnapshotWorkflow::RunNode,    &InputSnapshotWorkflow::RunChildren,
                &InputSnapshotWorkflow::RunCompare, &InputSnapshotWorkflow::RunCleanup,
                &InputSnapshotWorkflow::RunPublish, &InputSnapshotWorkflow::RunRoot,
            };

        try {
            while (work_.phase != Phase::Done && budget &&
                   std::chrono::steady_clock::now() < deadline) {
                if (work_.scene.input_snapshot_version_ != work_.source_version) {
                    throw std::logic_error("Input snapshot source changed during preparation");
                }
                const auto handler = kHandlers[static_cast<std::size_t>(work_.phase)];
                const auto used = (this->*handler)(budget, deadline);
                work_.completed += used;
                budget -= used;
                if (!used) {
                    return false;
                }
            }
        } catch (...) {
            work_.failed = true;
            throw;
        }
        return work_.phase == Phase::Done;
    }

private:
    using Phase = Scene::InputSnapshotWork::Phase;
    using PhaseHandler =
        std::size_t (InputSnapshotWorkflow::*)(std::size_t, std::chrono::steady_clock::time_point);

    std::size_t RunNode(std::size_t, std::chrono::steady_clock::time_point)
    {
        const auto &scene = work_.scene;
        if (work_.cursor == scene.nodes_.size()) {
            work_.phase = work_.changed ? Phase::Publish : Phase::Cleanup;
            return 1;
        }

        work_.snapshot.nodes.emplace_back();
        const auto *node = scene.nodes_[work_.cursor];
        work_.phase = Phase::Compare;
        if (!node || node->decorative || node->Content().kind == Kind::Visual) {
            return 1;
        }
        for (const auto *parent = node; parent; parent = scene.Parent(*parent)) {
            if (parent->Content().kind == Kind::Tooltip) {
                return 1;
            }
        }

        const SnapshotNode *resolved = work_.resolved_ &&
                                               work_.cursor < work_.resolved_->nodes.size() &&
                                               work_.resolved_->nodes[work_.cursor].id == node->id
                                           ? &work_.resolved_->nodes[work_.cursor]
                                           : nullptr;
        auto &item = work_.snapshot.nodes.back();
        item.id = node->id;
        item.parent = node->topology.Parent();
        item.bounds = resolved ? resolved->bounds : node->layout.bounds;
        item.radius = node->Content().contour_source || node->Content().contour_recipe
                          ? 0
                          : node->Content().style.radius;
        item.contour = resolved ? resolved->contour : node->Content().contour;
        item.scroll_offset = resolved ? resolved->scroll_offset : node->layout.scroll_offset;
        if (node->Content().kind == Kind::Slider) {
            item.slider_track = scene.SliderTrack(*node, item.bounds);
        }
        item.clip =
            (IsPopupKind(node->Content().kind) || node->Content().kind == Kind::ScrollView) ||
            node->Content().style.ClipsContent();
        item.visible =
            resolved ? SnapshotVisible(*work_.resolved_, node->id) : scene.IsVisible(*node);
        item.enabled = scene.IsEnabled(*node);
        item.interactive =
            scene.InOwnerModalScope(*node) &&
            (!scene.InputAction(*node).empty() ||
             (node->Content().kind == Kind::InteractionTarget ||
              (IsPopupKind(node->Content().kind) || node->Content().kind == Kind::ScrollView)));
        item.action = scene.InputAction(*node);
        item.gesture = node->Content().gesture;

        item.children.reserve(scene.Children(*node).size());
        work_.child_cursor = 0;
        work_.phase = Phase::Children;
        return 1;
    }

    std::size_t RunChildren(std::size_t, std::chrono::steady_clock::time_point)
    {
        const auto children = work_.scene.Children(*work_.scene.nodes_[work_.cursor]);
        if (work_.child_cursor < children.size()) {
            const auto *child = children[work_.child_cursor++];
            if (!child->decorative && child->Content().kind != Kind::Visual &&
                child->Content().kind != Kind::Tooltip) {
                auto &edges = work_.snapshot.nodes.back().children;
                if (!work_.changed &&
                    (edges.size() >= work_.previous->nodes[work_.cursor].children.size() ||
                     work_.previous->nodes[work_.cursor].children[edges.size()] != child->id)) {
                    work_.changed = true;
                }
                edges.push_back(child->id);
            }
        } else {
            work_.phase = Phase::Compare;
        }
        return 1;
    }

    std::size_t RunCompare(std::size_t, std::chrono::steady_clock::time_point)
    {
        if (!work_.changed && (InputSnapshotNodeFields(work_.snapshot.nodes.back()) !=
                                   InputSnapshotNodeFields(work_.previous->nodes[work_.cursor]) ||
                               work_.snapshot.nodes.back().children.size() !=
                                   work_.previous->nodes[work_.cursor].children.size())) {
            work_.changed = true;
        }
        ++work_.cursor;
        work_.phase = Phase::Node;
        return 1;
    }

    std::size_t RunCleanup(std::size_t, std::chrono::steady_clock::time_point)
    {
        if (!work_.snapshot.nodes.empty()) {
            work_.snapshot.nodes.pop_back();
        } else {
            work_.phase = Phase::Publish;
        }
        return 1;
    }

    std::size_t RunPublish(std::size_t, std::chrono::steady_clock::time_point)
    {
        const bool full_changed = work_.options_.dirty && work_.changed;
        if (full_changed &&
            work_.scene.input_snapshot_version_ == std::numeric_limits<std::uint64_t>::max()) {
            throw std::overflow_error("Scene input snapshot version exhausted");
        }

        if (!work_.options_.include_root) {
            work_.result = {};
            work_.result.valid = full_changed || work_.previous != nullptr;
            work_.result.passthrough = true;
            work_.result.full_changed = full_changed;
            work_.result.detached = work_.options_.detached;
            if (full_changed) {
                work_.result.pending_full =
                    std::make_shared<InputSnapshot>(std::move(work_.snapshot));
            } else {
                work_.result.reused_full = work_.previous;
            }
            work_.phase = Phase::Done;
            return 1;
        }

        const InputSnapshot *root_source = full_changed ? &work_.snapshot : work_.previous.get();
        auto reused_full = full_changed ? std::shared_ptr<const InputSnapshot>{} : work_.previous;
        work_.root = std::make_unique<Scene::RootInputSnapshotWork>(
            work_.scene, root_source, std::move(reused_full), full_changed,
            Scene::RootInputSnapshotWork::Options{
                work_.options_.force_root, work_.options_.detached, work_.options_.excluded});
        work_.phase = Phase::Root;
        return 1;
    }

    std::size_t RunRoot(std::size_t budget, std::chrono::steady_clock::time_point deadline)
    {
        const auto before = work_.root->completed;
        const bool ready = work_.root->Advance(budget, deadline);
        const auto used = work_.root->completed - before;
        if (!ready) {
            return used;
        }

        work_.result = work_.root->Take();
        if (work_.options_.dirty && work_.changed) {
            work_.result.pending_full = std::make_shared<InputSnapshot>(std::move(work_.snapshot));
        }
        work_.phase = Phase::Done;
        return used;
    }

    Scene::InputSnapshotWork &work_;
};

Scene::InputSnapshotWork::InputSnapshotWork(const Scene &owner,
                                            const SceneSnapshot *resolved_snapshot, Options options)
    : scene(owner), resolved_(resolved_snapshot), options_(options),
      previous(owner.input_snapshot_), source_version(owner.input_snapshot_version_)
{
    if (!options_.dirty) {
        phase = Phase::Publish;
        return;
    }

    snapshot.scene = scene.input_scene_id_;
    snapshot.popup_token = options_.close_popup_unavailable ? 0 : scene.PopupToken();
    snapshot.tooltip_node =
        options_.hide_tooltip_unavailable ? contracts::NodeId{} : scene.active_tooltip_;
    snapshot.tooltip_anchor =
        options_.hide_tooltip_unavailable ? contracts::NodeId{} : scene.tooltip_anchor_;
    snapshot.owner_modal_epoch = scene.owner_modal_epoch_;
    snapshot.root = scene.root_->id;
    snapshot.viewport = scene.viewport_;
    snapshot.nodes.reserve(scene.nodes_.size());
    changed = !previous || previous->popup_token != snapshot.popup_token ||
              previous->tooltip_node != snapshot.tooltip_node ||
              previous->tooltip_anchor != snapshot.tooltip_anchor ||
              previous->owner_modal_epoch != snapshot.owner_modal_epoch ||
              previous->root != snapshot.root || previous->viewport != snapshot.viewport ||
              previous->nodes.size() != scene.nodes_.size();
}

bool Scene::InputSnapshotWork::Advance(std::size_t budget,
                                       std::chrono::steady_clock::time_point deadline)
{
    if (failed || consumed) {
        throw std::logic_error("Unavailable input snapshot preparation");
    }

    InputSnapshotWorkflow workflow(*this);
    return workflow.Advance(budget, deadline);
}

Scene::PreparedInputSnapshots Scene::InputSnapshotWork::Take()
{
    if (failed || consumed || phase != Phase::Done) {
        throw std::logic_error("Input snapshot preparation is not ready");
    }
    consumed = true;
    return std::move(result);
}
} // namespace prism::runtime
