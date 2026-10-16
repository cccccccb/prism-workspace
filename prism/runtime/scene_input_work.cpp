#include "scene_input_work_p.hpp"
#include "scene_p.hpp"
#include <limits>
#include <stdexcept>
#include <tuple>

namespace prism::runtime {
namespace {
auto Fields(const InputSnapshotNode &node)
{
    return std::tie(node.id, node.parent, node.bounds, node.radius, node.contour,
                    node.scroll_offset, node.slider_track, node.clip, node.visible, node.enabled,
                    node.interactive, node.action, node.gesture);
}
} // namespace

Scene::InputSnapshotWork::InputSnapshotWork(Scene &owner)
    : scene(owner), previous(owner.input_snapshot_), dirty(owner.input_snapshot_dirty_),
      source_version(owner.input_snapshot_version_)
{
    if (!dirty) {
        phase = Phase::Publish;
        return;
    }
    snapshot.scene = scene.input_scene_id_;
    snapshot.popup_token = scene.PopupToken();
    snapshot.tooltip_node = scene.active_tooltip_;
    snapshot.tooltip_anchor = scene.tooltip_anchor_;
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
    if (failed) {
        throw std::logic_error("Failed input snapshot preparation cannot resume");
    }
    try {
        while (phase != Phase::Done && budget && std::chrono::steady_clock::now() < deadline) {
            if (scene.input_snapshot_version_ != source_version) {
                throw std::logic_error("Input snapshot source changed during preparation");
            }
            if (phase == Phase::Root) {
                const auto before = root->completed;
                const bool ready = root->Advance(budget, deadline);
                const auto used = root->completed - before;
                completed += used;
                budget -= used;
                if (!ready) {
                    return false;
                }
                scene.input_snapshot_dirty_ = false;
                phase = Phase::Done;
                continue;
            }
            Step();
            --budget;
            ++completed;
        }
    } catch (...) {
        failed = true;
        throw;
    }
    return phase == Phase::Done;
}

void Scene::InputSnapshotWork::Step()
{
    if (phase == Phase::Node) {
        if (cursor == scene.nodes_.size()) {
            phase = changed ? Phase::Publish : Phase::Cleanup;
            return;
        }
        snapshot.nodes.emplace_back();
        const auto *node = scene.nodes_[cursor];
        phase = Phase::Compare;
        if (!node || node->decorative || node->Content().kind == Kind::Visual) {
            return;
        }
        for (const auto *parent = node; parent; parent = scene.Parent(*parent)) {
            if (parent->Content().kind == Kind::Tooltip) {
                return;
            }
        }
        auto &item = snapshot.nodes.back();
        item.id = node->id;
        item.parent = node->topology.Parent();
        item.bounds = node->layout.bounds;
        item.radius = node->Content().contour_source || node->Content().contour_recipe
                          ? 0
                          : node->Content().style.radius;
        item.contour = node->Content().contour;
        item.scroll_offset = node->layout.scroll_offset;
        if (node->Content().kind == Kind::Slider) {
            item.slider_track = scene.SliderTrack(*node);
        }
        item.clip =
            (IsPopupKind(node->Content().kind) || node->Content().kind == Kind::ScrollView) ||
            node->Content().style.clip || node->Content().style.overflow == "clip";
        item.visible = scene.IsVisible(*node);
        item.enabled = scene.IsEnabled(*node);
        item.interactive =
            scene.InOwnerModalScope(*node) &&
            (!scene.InputAction(*node).empty() ||
             (node->Content().kind == Kind::InteractionTarget ||
              (IsPopupKind(node->Content().kind) || node->Content().kind == Kind::ScrollView)));
        item.action = scene.InputAction(*node);
        item.gesture = node->Content().gesture;

        item.children.reserve(scene.Children(*node).size());
        child_cursor = 0;
        phase = Phase::Children;
    } else if (phase == Phase::Children) {
        const auto children = scene.Children(*scene.nodes_[cursor]);
        if (child_cursor < children.size()) {
            const auto *child = children[child_cursor++];
            if (!child->decorative && child->Content().kind != Kind::Visual &&
                child->Content().kind != Kind::Tooltip) {
                auto &edges = snapshot.nodes.back().children;
                if (!changed && (edges.size() >= previous->nodes[cursor].children.size() ||
                                 previous->nodes[cursor].children[edges.size()] != child->id)) {
                    changed = true;
                }
                edges.push_back(child->id);
            }
        } else {
            phase = Phase::Compare;
        }
    } else if (phase == Phase::Compare) {
        if (!changed &&
            (Fields(snapshot.nodes.back()) != Fields(previous->nodes[cursor]) ||
             snapshot.nodes.back().children.size() != previous->nodes[cursor].children.size())) {
            changed = true;
        }
        ++cursor;
        phase = Phase::Node;
    } else if (phase == Phase::Cleanup) {
        if (!snapshot.nodes.empty()) {
            snapshot.nodes.pop_back();
        } else {
            phase = Phase::Publish;
        }
    } else if (phase == Phase::Publish) {
        std::shared_ptr<const InputSnapshot> pending;
        if (dirty && changed) {
            if (scene.input_snapshot_version_ == std::numeric_limits<std::uint64_t>::max()) {
                throw std::overflow_error("Scene input snapshot version exhausted");
            }
            snapshot.version = scene.input_snapshot_version_ + 1;
            pending = std::make_shared<const InputSnapshot>(std::move(snapshot));
        }
        root = std::make_unique<RootInputSnapshotWork>(scene, false, std::move(pending));
        phase = Phase::Root;
    }
}
} // namespace prism::runtime
