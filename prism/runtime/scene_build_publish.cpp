#include "scene_build_publish_p.hpp"
#include "scene_p.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

namespace prism::runtime {
FrameBuildPublisher::FrameBuildPublisher(Scene &scene) noexcept : scene_(scene)
{
}

void FrameBuildPublisher::ApplySnapshotGeometry(const Scene::BuildPreparation &work)
{
    for (const auto &item : work.snapshot.nodes) {
        if (work.layout_changed) {
            scene_.ApplyResolvedLayoutNode(item);
        }
        if (!item.id) {
            continue;
        }
        const auto *node = scene_.Find(item.id);
        if (!node) {
            continue;
        }
        const auto &content = node->Content();
        if (content.contour != item.contour || content.contour_request != item.contour_request ||
            content.contour_prepared != item.contour_prepared ||
            content.popup_placement != item.popup_placement) {
            auto &changed = scene_.EditNode(item.id)->EditContent();
            changed.contour = item.contour;
            changed.contour_request = item.contour_request;
            changed.contour_prepared = item.contour_prepared;
            changed.popup_placement = item.popup_placement;
        }
    }
    if (work.layout_changed) {
        ++scene_.layout_count_;
        scene_.input_dirty_ = true;
    }
}

void FrameBuildPublisher::ApplyFloatingDecisions(const Scene::BuildPreparation &work)
{
    if (work.close_popup_unavailable && scene_.active_popup_) {
        scene_.ClosePopup(PopupCloseReason::Unavailable);
    }
    if (work.hide_tooltip_unavailable && scene_.active_tooltip_) {
        scene_.HideTooltip(true);
    }
}

void FrameBuildPublisher::ReconcileInteractionGeometry()
{
    if (scene_.hit_geometry_dirty_) {
        scene_.PrepareInputGeometry();
        scene_.RefreshInputGeometry();
        scene_.ResolveInteractionStyles();
        scene_.hit_geometry_dirty_ = false;
    } else if (scene_.state_styles_dirty_) {
        scene_.ResolveInteractionStyles();
    }
}

void FrameBuildPublisher::RevokeAdoptedPopupWithoutDirty()
{
    if (!scene_.popup_surface_adoption_) {
        return;
    }

    const auto trusted = scene_.popup_surface_adoption_->trusted_input;
    for (const auto &[index, offset] : scene_.popup_surface_adoption_->scroll_offsets) {
        if (index < scene_.nodes_.size() && scene_.nodes_[index] &&
            scene_.nodes_[index]->Content().kind == Kind::ScrollView &&
            scene_.popup_surface_adoption_->plan.input_snapshot->Find(scene_.nodes_[index]->id)) {
            scene_.EditNode(scene_.nodes_[index]->id)->layout.scroll_offset = offset;
        }
    }
    if (const auto *popup = scene_.Find(scene_.popup_surface_adoption_->plan.request.active_node)) {
        scene_.CancelScrolledInput(*popup);
    }
    std::erase_if(scene_.input_state_->pointers,
                  [&trusted](const Scene::InputState::Pointer &pointer) {
                      return pointer.snapshot == trusted;
                  });
    scene_.popup_surface_adoption_.reset();
    scene_.input_dirty_ = true;
}

void FrameBuildPublisher::FinalizePopupPublication(Scene::BuildPreparation &work,
                                                   FrameBuildPublication &publication)
{
    if (work.popup_parent_configure_generation) {
        scene_.popup_parent_configure_generation_ = work.popup_parent_configure_generation;
    }

    if (work.popup_source && work.popup_request) {
        const bool revisions_changed =
            work.popup_request->scene_revision != scene_.transaction_revision_ ||
            work.popup_request->pixels_revision != scene_.pixels_revision_;
        const std::uint64_t input_version =
            work.popup_source->input ? work.popup_source->input->version : 0;
        const bool input_version_changed =
            work.popup_plan && work.popup_plan->input_snapshot && input_version &&
            work.popup_plan->input_snapshot->version != input_version;
        if (revisions_changed) {
            work.popup_request->scene_revision = scene_.transaction_revision_;
            work.popup_request->pixels_revision = scene_.pixels_revision_;
            work.popup_source->metadata.scene_revision = scene_.transaction_revision_;
            work.popup_source->metadata.pixels_revision = scene_.pixels_revision_;
        }
        if ((revisions_changed || input_version_changed) && work.popup_plan &&
            work.popup_plan->prepared) {
            auto updated = std::make_shared<PopupSurfacePrepared>(*work.popup_plan->prepared);
            if (revisions_changed) {
                work.popup_plan->request.scene_revision = scene_.transaction_revision_;
                work.popup_plan->request.pixels_revision = scene_.pixels_revision_;
                updated->values.request.scene_revision = scene_.transaction_revision_;
                updated->values.request.pixels_revision = scene_.pixels_revision_;
            }
            if (input_version_changed) {
                auto snapshot = std::make_shared<InputSnapshot>(*work.popup_plan->input_snapshot);
                snapshot->version = input_version;
                work.popup_plan->input_snapshot = snapshot;
                updated->values.input_snapshot = std::move(snapshot);
            }
            work.popup_plan->prepared = std::move(updated);
        }
        scene_.popup_surface_source_ = std::move(work.popup_source);
        publication.popup_surface_request = std::move(work.popup_request);
    } else if (!work.input_only || work.popup_metadata_refreshed || work.revoke_popup_adoption) {
        scene_.popup_surface_source_.reset();
    }

    if (work.popup_plan) {
        scene_.popup_surface_prepared_ = work.popup_plan->prepared;
        ++scene_.popup_surface_preparation_stats_.preparations;
        if (work.popup_plan->prepared && work.popup_plan->prepared->layout_reused) {
            ++scene_.popup_surface_preparation_stats_.layout_reuses;
        } else {
            ++scene_.popup_surface_preparation_stats_.layouts;
        }
        publication.popup_surface_plan = std::move(work.popup_plan);
    }

    publication.separate_surface_excluded =
        work.exclude_native_from_parent && !work.revoke_popup_adoption;
    publication.popup_inline_rendered = work.popup_inline_rendered;
    publication.popup_adoption_revoked = work.revoke_popup_adoption;
    publication.popup_fallback_rejected = work.popup_fallback_rejected;
    publication.rejected_popup_identity = work.rejected_popup_identity;
    publication.popup_diagnostic = std::move(work.popup_diagnostic);
}

FrameBuildPublication FrameBuildPublisher::Publish()
{
    if (!scene_.build_preparation_ || scene_.build_preparation_->failed) {
        throw std::logic_error("Scene build is not ready");
    }
    if (scene_.build_preparation_->stale || !scene_.IsBuildCurrent()) {
        scene_.build_preparation_.reset();
        return {};
    }
    if (scene_.build_preparation_->phase != Scene::BuildPreparation::Phase::Done) {
        throw std::logic_error("Scene build is not ready");
    }

    auto work = std::move(scene_.build_preparation_);
    ++scene_.build_calls_;

    FrameBuildPublication publication;
    if (work->empty_scene) {
        publication.status = FrameBuildPublishStatus::Empty;
        return publication;
    }

    if (work->input_only) {
        if (work->close_popup_unavailable) {
            ApplyFloatingDecisions(*work);
        }
        if (work->revoke_popup_adoption) {
            RevokeAdoptedPopupWithoutDirty();
        }
        scene_.ApplyPreparedInputSnapshots(std::move(work->prepared_input));
        if (work->popup_metadata_refreshed && work->popup_snapshot_view) {
            scene_.popup_snapshot_ = std::move(work->popup_snapshot_view);
            scene_.popup_snapshot_revision_ = scene_.transaction_revision_;
        }
        FinalizePopupPublication(*work, publication);
        publication.status = FrameBuildPublishStatus::InputOnly;
        publication.input_snapshot = scene_.InputGeometry();
        return publication;
    }

    ApplySnapshotGeometry(*work);
    if (scene_.animation_state_) {
        scene_.animation_state_->CommitPreparedFlips(scene_, work->prepared_flips,
                                                     work->layout_changed, scene_.AnimationNowNs());
    }
    if (work->flip_composite_dirty) {
        scene_.input_dirty_ = true;
        scene_.Invalidate(Dirty::Composite);
    }
    for (auto &update : work->text_updates) {
        scene_.ApplyTextVisualUpdate(std::move(update));
    }
    ApplyFloatingDecisions(*work);
    if (work->revoke_popup_adoption) {
        RevokeAdoptedPopupWithoutDirty();
    }
    ReconcileInteractionGeometry();
    scene_.ApplyPreparedInputSnapshots(std::move(work->prepared_input));

    if (!scene_.paint_state_ && work->paint_state) {
        scene_.paint_state_ = std::move(work->paint_state);
    }
    if (work->native_root) {
        scene_.popup_snapshot_ =
            work->popup_snapshot_view
                ? std::move(work->popup_snapshot_view)
                : std::make_shared<const SceneSnapshot>(std::move(work->snapshot));
    } else {
        scene_.popup_snapshot_.reset();
    }
    scene_.render_tree_ = std::move(work->next);
    scene_.popup_snapshot_window_ = work->window;
    scene_.popup_snapshot_revision_ = scene_.transaction_revision_;
    scene_.popup_snapshot_pixels_revision_ = scene_.pixels_revision_;
    ++scene_.generation_;
    scene_.dirty_ = Has(scene_.dirty_, Dirty::Composite) ? Dirty::Composite : Dirty::None;

    FinalizePopupPublication(*work, publication);
    publication.status = FrameBuildPublishStatus::Published;
    publication.display_list = std::move(work->result);
    publication.input_snapshot = scene_.InputGeometry();
    return publication;
}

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
        full_snapshot = std::move(prepared.pending_full);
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

FrameBuildPublication Scene::PublishBuild()
{
    FrameBuildPublisher publisher(*this);
    return publisher.Publish();
}

std::optional<contracts::DisplayList> Scene::TakeBuild()
{
    auto published = PublishBuild();
    return std::move(published.display_list);
}
} // namespace prism::runtime
