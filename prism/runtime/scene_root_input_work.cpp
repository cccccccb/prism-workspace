#include "scene_input_work_p.hpp"
#include "scene_p.hpp"
#include <algorithm>
#include <limits>
#include <stdexcept>

namespace prism::runtime {
Scene::RootInputSnapshotWork::RootInputSnapshotWork(Scene &owner, bool force,
                                                    std::shared_ptr<const InputSnapshot> pending)
    : scene(owner), source(pending ? std::move(pending) : owner.input_snapshot_),
      detached(owner.HasPopupSurfacePresentation()), source_version(owner.input_snapshot_version_)
{
    if (!source) {
        done = true;
        return;
    }
    if (!force && ((!detached && !scene.root_surface_input_snapshot_) ||
                   (scene.root_surface_input_source_ == source &&
                    static_cast<bool>(scene.root_surface_input_snapshot_) == detached))) {
        passthrough = true;
        return;
    }
    if (std::max(source_version, source->version) == std::numeric_limits<std::uint64_t>::max()) {
        throw std::overflow_error("Scene input snapshot version exhausted");
    }
    snapshot.scene = source->scene;
    snapshot.popup_token = source->popup_token;
    snapshot.owner_modal_epoch = source->owner_modal_epoch;
    snapshot.tooltip_node = source->tooltip_node;
    snapshot.tooltip_anchor = source->tooltip_anchor;
    snapshot.root = source->root;
    snapshot.viewport = source->viewport;
    snapshot.nodes.reserve(source->nodes.size());
    excluded = detached ? scene.NativeSurfaceRoot() : contracts::NodeId{};
}

bool Scene::RootInputSnapshotWork::Advance(std::size_t budget,
                                           std::chrono::steady_clock::time_point deadline)
{
    if (failed) {
        throw std::logic_error("Failed input snapshot preparation cannot resume");
    }
    try {
        while (!done && budget && std::chrono::steady_clock::now() < deadline) {
            Step();
            --budget;
            ++completed;
        }
    } catch (...) {
        failed = true;
        throw;
    }
    return done;
}

void Scene::RootInputSnapshotWork::Step()
{
    if (scene.input_snapshot_version_ != source_version) {
        throw std::logic_error("Input snapshot source changed during projection");
    }
    if (passthrough) {
        scene.input_snapshot_ = source;
        scene.input_snapshot_version_ = std::max(source_version, source->version);
        scene.root_surface_input_source_ = source;
        done = true;
        return;
    }
    if (cursor == source->nodes.size()) {
        snapshot.version = std::max(source_version, source->version) + 1;
        auto ready = std::make_shared<const InputSnapshot>(std::move(snapshot));
        scene.input_snapshot_version_ = ready->version;
        scene.input_snapshot_ = source;
        if (detached) {
            scene.root_surface_input_snapshot_ = std::move(ready);
        } else {
            scene.input_snapshot_ = std::move(ready);
            scene.root_surface_input_snapshot_.reset();
        }
        scene.root_surface_input_source_ = scene.input_snapshot_;
        done = true;
        return;
    }
    const auto &item = source->nodes[cursor];
    if (copying_children) {
        if (child_cursor < item.children.size()) {
            const auto child = item.children[child_cursor++];
            if (child != excluded) {
                snapshot.nodes.back().children.push_back(child);
            }
        } else {
            copying_children = false;
            ++cursor;
        }
        return;
    }
    snapshot.nodes.emplace_back();
    if (excluded) {
        for (auto *ancestor = &item; ancestor; ancestor = source->Find(ancestor->parent)) {
            if (ancestor->id == excluded) {
                ++cursor;
                return;
            }
        }
    }
    auto &next = snapshot.nodes.back();
    next.id = item.id;
    next.parent = item.parent;
    next.bounds = item.bounds;
    next.radius = item.radius;
    next.contour = item.contour;
    next.scroll_offset = item.scroll_offset;
    next.slider_track = item.slider_track;
    next.clip = item.clip;
    next.visible = item.visible;
    next.enabled = item.enabled;
    next.interactive = item.interactive;
    next.action = item.action;
    next.gesture = item.gesture;
    next.children.reserve(item.children.size());
    child_cursor = 0;
    copying_children = true;
}

void Scene::UpdateRootSurfaceInputSnapshot(bool force)
{
    RootInputSnapshotWork work(*this, force);
    while (!work.Advance(1024, std::chrono::steady_clock::time_point::max())) {
    }
}
} // namespace prism::runtime
