#include "prism/contracts/rounded_region.hpp"
#include "scene_contour_p.hpp"
#include "scene_input_work_p.hpp"
#include "scene_p.hpp"
#include <atomic>
#include <limits>
#include <stdexcept>

namespace prism::runtime {

std::uint64_t Scene::NextInputSceneId()
{
    static std::atomic<std::uint64_t> next{1};
    auto value = next.load(std::memory_order_relaxed);
    while (value < std::numeric_limits<std::uint64_t>::max()) {
        if (next.compare_exchange_weak(value, value + 1, std::memory_order_relaxed)) {
            return value;
        }
    }
    throw std::overflow_error("Scene input identity exhausted");
}

std::shared_ptr<const InputSnapshot> Scene::InputGeometry() const noexcept
{
    return root_surface_input_snapshot_ ? root_surface_input_snapshot_ : input_snapshot_;
}

std::shared_ptr<const InputSnapshot> Scene::CaptureInputSnapshot()
{
    if (!root_ || !scene_detail::ValidSize(viewport_) || Has(dirty_, Dirty::Layout)) {
        throw std::logic_error("Input snapshot requires resolved layout");
    }

    input_snapshot_dirty_ = input_snapshot_dirty_ || hit_geometry_dirty_;
    UpdateInputSnapshot();
    return InputGeometry();
}

std::shared_ptr<const InputSnapshot> Scene::CaptureLayoutGeometrySnapshot()
{
    CaptureInputSnapshot();

    auto snapshot = *input_snapshot_;
    snapshot.scene = 0;
    snapshot.version = 0;
    return std::make_shared<const InputSnapshot>(std::move(snapshot));
}

void Scene::UpdateInputSnapshot()
{
    InputSnapshotWork work(*this, nullptr,
                           InputSnapshotWork::Options{input_snapshot_dirty_, false, false,
                                                      HasPopupSurfacePresentation(),
                                                      NativeSurfaceRoot(), false});
    while (!work.Advance(1024, std::chrono::steady_clock::time_point::max())) {
    }
    ApplyPreparedInputSnapshots(work.Take());
}

bool Scene::ApplyInputSnapshot(const std::shared_ptr<const InputSnapshot> &snapshot)
{
    if (!CurrentOwnerModalSnapshot(snapshot.get()) || snapshot->version <= applied_input_version_) {
        return false;
    }

    PrepareInputGeometry();
    for (auto &pointer : input_state_->pointers) {
        if (pointer.submitted && !IsPopupInputSnapshot(pointer.snapshot.get())) {
            pointer.snapshot = snapshot;
        }
    }
    for (auto &touch : input_state_->touches) {
        if (touch.submitted && !IsPopupInputSnapshot(touch.snapshot.get())) {
            touch.snapshot = snapshot;
        }
    }
    ReconcileSliderGeometry(*snapshot);
    applied_input_version_ = snapshot->version;
    applied_owner_modal_epoch_ = snapshot->owner_modal_epoch;
    const auto pixels = pixels_revision_;
    RefreshInputGeometry();
    ResolveInteractionStyles();
    return pixels != pixels_revision_;
}

bool Scene::IsInputSnapshotAdopted(const InputSnapshot &snapshot) const noexcept
{
    return CurrentOwnerModalSnapshot(&snapshot) && snapshot.version &&
           snapshot.version == applied_input_version_ &&
           snapshot.owner_modal_epoch == applied_owner_modal_epoch_;
}

bool Scene::IsInteractive(contracts::NodeId id, const InputSnapshot *snapshot) const
{
    const auto *item =
        snapshot && snapshot->scene == input_scene_id_ ? snapshot->Find(id) : nullptr;
    const auto *node = Find(id);
    if (HasPopupSurfacePresentation() && !IsPopupInputSnapshot(snapshot) && node &&
        DescendantOf(node, *Find(NativeSurfaceRoot()))) {
        return false;
    }
    return CurrentOwnerModalSnapshot(snapshot) && snapshot->popup_token == PopupToken() && item &&
           item->visible && item->enabled && item->interactive && IsInteractive(id) &&
           item->action == InputAction(*node) && item->gesture == node->Content().gesture &&
           CurrentScrollGeometry(*node, *snapshot);
}

std::optional<HitResult> Scene::Hit(const InputSnapshotNode &node, contracts::LogicalPoint point,
                                    const InputSnapshot &snapshot) const
{
    const auto *live = Find(node.id);
    if ((owner_modal_ && (!live || !CanTraverseOwnerModal(*live))) || !node.visible ||
        !node.enabled) {
        return std::nullopt;
    }
    const bool rounded_inside =
        SceneShapeContains({{node.bounds, node.radius}, node.contour}, point);
    if (node.clip && !rounded_inside) {
        return std::nullopt;
    }

    for (auto it = node.children.rbegin(); it != node.children.rend(); ++it) {
        const auto *child = snapshot.Find(*it);
        if (child) {
            if (auto hit = Hit(*child, point, snapshot)) {
                return hit;
            }
        }
    }
    if (rounded_inside && node.interactive && (!owner_modal_ || InOwnerModalScope(*live))) {
        return HitResult{node.id, {point.x - node.bounds.x, point.y - node.bounds.y}};
    }
    return std::nullopt;
}

std::optional<HitResult> Scene::HitTest(contracts::LogicalPoint point,
                                        const InputSnapshot &snapshot) const
{
    const auto *root = snapshot.Find(snapshot.root);
    if (!CurrentOwnerModalSnapshot(&snapshot) || !root || !std::isfinite(point.x) ||
        !std::isfinite(point.y) ||
        !scene_detail::Inside({0, 0, snapshot.viewport.width, snapshot.viewport.height}, point)) {
        return std::nullopt;
    }
    return Hit(*root, point, snapshot);
}

std::optional<HitResult> Scene::InputHit(contracts::LogicalPoint point,
                                         const std::shared_ptr<const InputSnapshot> &snapshot,
                                         bool submitted) const
{
    if (submitted) {
        const auto hit = snapshot ? HitTest(point, *snapshot) : std::nullopt;
        return hit && IsInteractive(hit->node, snapshot.get()) ? hit : std::nullopt;
    }
    return scene_detail::Inside({0, 0, viewport_.width, viewport_.height}, point) ? HitTest(point)
                                                                                  : std::nullopt;
}

} // namespace prism::runtime
