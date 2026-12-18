#include "scene_input_work_p.hpp"
#include "scene_p.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>
#include <utility>

namespace prism::runtime {
class RootInputSnapshotWorkflow {
public:
    explicit RootInputSnapshotWorkflow(Scene::RootInputSnapshotWork &work) noexcept : work_(work)
    {
    }

    bool Advance(std::size_t budget, std::chrono::steady_clock::time_point deadline)
    {
        static constexpr std::array<PhaseHandler, static_cast<std::size_t>(Phase::Done)> kHandlers =
            {
                &RootInputSnapshotWorkflow::RunPassthrough,
                &RootInputSnapshotWorkflow::RunNode,
                &RootInputSnapshotWorkflow::RunChildren,
            };

        try {
            while (work_.phase != Phase::Done && budget &&
                   std::chrono::steady_clock::now() < deadline) {
                if (work_.scene.input_snapshot_version_ != work_.source_version) {
                    throw std::logic_error("Input snapshot source changed during projection");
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
    using Phase = Scene::RootInputSnapshotWork::Phase;
    using PhaseHandler = std::size_t (RootInputSnapshotWorkflow::*)(
        std::size_t, std::chrono::steady_clock::time_point);

    std::size_t RunPassthrough(std::size_t, std::chrono::steady_clock::time_point)
    {
        work_.phase = Phase::Done;
        return 1;
    }

    std::size_t RunNode(std::size_t, std::chrono::steady_clock::time_point)
    {
        if (work_.cursor == work_.source->nodes.size()) {
            work_.phase = Phase::Done;
            return 1;
        }

        const auto &item = work_.source->nodes[work_.cursor];
        work_.snapshot.nodes.emplace_back();
        if (work_.excluded) {
            for (auto *ancestor = &item; ancestor;
                 ancestor = work_.source->Find(ancestor->parent)) {
                if (ancestor->id == work_.excluded) {
                    ++work_.cursor;
                    return 1;
                }
            }
        }

        auto &next = work_.snapshot.nodes.back();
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
        work_.child_cursor = 0;
        work_.phase = Phase::Children;
        return 1;
    }

    std::size_t RunChildren(std::size_t, std::chrono::steady_clock::time_point)
    {
        const auto &item = work_.source->nodes[work_.cursor];
        if (work_.child_cursor < item.children.size()) {
            const auto child = item.children[work_.child_cursor++];
            if (child != work_.excluded) {
                work_.snapshot.nodes.back().children.push_back(child);
            }
        } else {
            work_.phase = Phase::Node;
            ++work_.cursor;
        }
        return 1;
    }

    Scene::RootInputSnapshotWork &work_;
};

Scene::RootInputSnapshotWork::RootInputSnapshotWork(
    const Scene &owner, const InputSnapshot *source_snapshot,
    std::shared_ptr<const InputSnapshot> reused_full, bool full_changed, Options options)
    : scene(owner), source(source_snapshot), reused_full_(std::move(reused_full)),
      full_changed_(full_changed),
      excluded(options.detached ? options.excluded : contracts::NodeId{}),
      detached(options.detached), source_version(owner.input_snapshot_version_)
{
    if (!source) {
        phase = Phase::Done;
        return;
    }

    if (!options.force && ((!detached && !scene.root_surface_input_snapshot_) ||
                           (!full_changed_ && scene.root_surface_input_source_ == reused_full_ &&
                            static_cast<bool>(scene.root_surface_input_snapshot_) == detached))) {
        passthrough = true;
        phase = Phase::Passthrough;
        return;
    }

    const auto version_ceiling =
        std::max(source_version, source->version) + (full_changed_ ? 1 : 0);
    if (version_ceiling == std::numeric_limits<std::uint64_t>::max()) {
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
    phase = Phase::Node;
}

bool Scene::RootInputSnapshotWork::Advance(std::size_t budget,
                                           std::chrono::steady_clock::time_point deadline)
{
    if (failed || consumed) {
        throw std::logic_error("Unavailable input snapshot preparation");
    }

    RootInputSnapshotWorkflow workflow(*this);
    return workflow.Advance(budget, deadline);
}

Scene::PreparedInputSnapshots Scene::RootInputSnapshotWork::Take()
{
    if (failed || consumed || phase != Phase::Done) {
        throw std::logic_error("Root input snapshot preparation is not ready");
    }
    consumed = true;

    PreparedInputSnapshots output;
    output.valid = source != nullptr;
    output.passthrough = passthrough;
    output.full_changed = full_changed_;
    output.root_changed = source != nullptr && !passthrough;
    output.detached = detached;
    output.reused_full = std::move(reused_full_);
    if (output.root_changed) {
        output.pending_root = std::move(snapshot);
    }
    return output;
}

void Scene::UpdateRootSurfaceInputSnapshot(bool force)
{
    RootInputSnapshotWork work(
        *this, input_snapshot_.get(), input_snapshot_, false,
        RootInputSnapshotWork::Options{force, HasPopupSurfacePresentation(), NativeSurfaceRoot()});
    while (!work.Advance(1024, std::chrono::steady_clock::time_point::max())) {
    }
    ApplyPreparedInputSnapshots(work.Take());
}
} // namespace prism::runtime
