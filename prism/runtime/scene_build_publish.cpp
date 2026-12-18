#include "scene_build_p.hpp"
#include "scene_p.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

namespace prism::runtime {
void Scene::ReconcileForBuild()
{
    ReconcileTooltipAvailability();
    ReconcileOwnerModal();
    ReconcilePopup();
    ResolveInteractionStyles();
}

void Scene::ApplyPreparedInputSnapshots(PreparedInputSnapshots prepared)
{
    if (!prepared.valid) {
        input_snapshot_dirty_ = false;
        return;
    }

    std::shared_ptr<const InputSnapshot> full_snapshot = prepared.reused_full;
    if (prepared.full_changed) {
        if (!prepared.pending_full) {
            throw std::logic_error("Missing prepared input snapshot payload");
        }
        if (input_snapshot_version_ == std::numeric_limits<std::uint64_t>::max()) {
            throw std::overflow_error("Scene input snapshot version exhausted");
        }
        prepared.pending_full->version = ++input_snapshot_version_;
        full_snapshot = std::make_shared<const InputSnapshot>(std::move(*prepared.pending_full));
    }

    if (prepared.passthrough) {
        input_snapshot_ = full_snapshot;
        if (input_snapshot_) {
            input_snapshot_version_ = std::max(input_snapshot_version_, input_snapshot_->version);
        }
        root_surface_input_source_ = input_snapshot_;
        input_snapshot_dirty_ = false;
        return;
    }

    if (!prepared.pending_root) {
        throw std::logic_error("Missing prepared root input snapshot payload");
    }
    if (input_snapshot_version_ == std::numeric_limits<std::uint64_t>::max()) {
        throw std::overflow_error("Scene input snapshot version exhausted");
    }
    prepared.pending_root->version = ++input_snapshot_version_;
    auto root_snapshot = std::make_shared<const InputSnapshot>(std::move(*prepared.pending_root));
    if (prepared.detached) {
        input_snapshot_ = std::move(full_snapshot);
        root_surface_input_snapshot_ = std::move(root_snapshot);
    } else {
        input_snapshot_ = std::move(root_snapshot);
        root_surface_input_snapshot_.reset();
    }
    root_surface_input_source_ = input_snapshot_;
    input_snapshot_dirty_ = false;
}

std::optional<contracts::DisplayList> Scene::PublishBuild()
{
    if (!build_preparation_ || build_preparation_->failed) {
        throw std::logic_error("Scene build is not ready");
    }
    if (build_preparation_->stale || !IsBuildCurrent()) {
        build_preparation_.reset();
        return std::nullopt;
    }
    if (build_preparation_->phase != BuildPreparation::Phase::Done) {
        throw std::logic_error("Scene build is not ready");
    }

    auto work = std::move(build_preparation_);
    ++build_calls_;
    if (work->empty_scene) {
        return std::nullopt;
    }
    if (work->input_only) {
        ApplyPreparedInputSnapshots(std::move(work->prepared_input));
        return std::nullopt;
    }

    for (const auto &item : work->snapshot.nodes) {
        if (work->layout_changed) {
            ApplyResolvedLayoutNode(item);
        }
        if (!item.id) {
            continue;
        }
        const auto *node = Find(item.id);
        if (!node) {
            continue;
        }
        const auto &content = node->Content();
        if (content.contour != item.contour || content.contour_request != item.contour_request ||
            content.contour_prepared != item.contour_prepared ||
            content.popup_placement != item.popup_placement) {
            auto &changed = EditNode(item.id)->EditContent();
            changed.contour = item.contour;
            changed.contour_request = item.contour_request;
            changed.contour_prepared = item.contour_prepared;
            changed.popup_placement = item.popup_placement;
        }
    }
    if (work->layout_changed) {
        ++layout_count_;
        input_dirty_ = true;
    }

    for (auto &update : work->text_updates) {
        ApplyTextVisualUpdate(std::move(update));
    }

    if (work->close_popup_unavailable && active_popup_) {
        ClosePopup(PopupCloseReason::Unavailable);
    }
    if (work->hide_tooltip_unavailable && active_tooltip_) {
        HideTooltip(true);
    }

    if (hit_geometry_dirty_) {
        PrepareInputGeometry();
        RefreshInputGeometry();
        ResolveInteractionStyles();
        hit_geometry_dirty_ = false;
    } else if (state_styles_dirty_) {
        ResolveInteractionStyles();
    }

    ApplyPreparedInputSnapshots(std::move(work->prepared_input));

    if (!paint_state_ && work->paint_state) {
        paint_state_ = std::move(work->paint_state);
    }
    popup_snapshot_ = work->native_root
                          ? std::make_shared<const SceneSnapshot>(std::move(work->snapshot))
                          : std::shared_ptr<const SceneSnapshot>{};
    render_tree_ = std::move(work->next);
    popup_surface_source_.reset();
    popup_snapshot_window_ = work->window;
    popup_snapshot_revision_ = transaction_revision_;
    popup_snapshot_pixels_revision_ = pixels_revision_;
    ++generation_;
    dirty_ = Has(dirty_, Dirty::Composite) ? Dirty::Composite : Dirty::None;
    return std::move(work->result);
}

std::optional<contracts::DisplayList> Scene::TakeBuild()
{
    return PublishBuild();
}
} // namespace prism::runtime
