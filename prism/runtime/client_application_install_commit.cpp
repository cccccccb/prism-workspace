#include "client_application_p.hpp"

namespace prism::sdk {
void ClientApplication::Impl::CommitScene(runtime::UiLoadId load,
                                          std::unique_ptr<runtime::Scene> next,
                                          const std::set<std::uint64_t> &images)
{
    auto next_images = images;
    std::set<std::uint64_t> next_ghost_images;
    next->EnableAnimations();
    if (scene) {
        next->AdoptTransitionsFrom(*scene);
        next->CollectExitGhostImages(next_ghost_images);
    }
    QueueRenderInstallUi(load);

    frame_coordinator.Cancel(*this);
    if (scene) {
        scene->CancelInput();
        CollectGestureEvents();
        CollectControlEvents();
        AddSceneStats(render_stats, scene->GetRenderStats());
    }
    ResetPopupSurface();
    std::set<std::uint64_t> keep = next_images;
    keep.insert(next_ghost_images.begin(), next_ghost_images.end());
    ReleaseUnusedImages(keep);
    preloaded_images.clear();
    preloaded_ui = {};
    scene = std::move(next);
    scene_images.swap(next_images);
    ghost_pinned_images.swap(next_ghost_images);
    installed_ui = load;
    animation_worker_active = false;
    frame_preparation_pending = false;
    animation_deadline_ns.reset();
    pending_animation_finish_sequence.reset();
    ui_presentation.Install(load);
    last_list.reset();
    last_list_inline_popup = false;
    last_image_uses.reset();
    queued_frame.reset();
    ui_submitted_frame.reset();
    ui_root_metadata_frame.reset();
    force_frame_capture = true;
}

bool ClientApplication::Impl::OpenWindow(runtime::LoadDiagnostic *diagnostic,
                                         const runtime::ComponentSource &source)
{
    std::string failure;
    std::string detail;
    if (!OpenRenderWorker(&failure, &detail)) {
        if (diagnostic) {
            *diagnostic = {runtime::LoadStage::Install, source, 0,
                           failure.empty() ? "Wayland window open failed" : std::move(failure)};
        }
        return false;
    }
    opened_once = true;
    return true;
}

bool ClientApplication::Impl::CommitInstall(const runtime::BindingValues &bindings,
                                            runtime::LoadDiagnostic *diagnostic)
{
    auto &stage = *install;
    if (stage.constructed_theme != theme ||
        (stage.regions && stage.transaction_revision != scene->TransactionRevision())) {
        stage.ResetCandidate();
        ++install_stats.budget_yields;
        return true; // Rebase using the current live tree on the next owner turn.
    }

    std::string failure;
    const auto viewport = ui_configure_count
                              ? ui_metrics.logical_size
                              : contracts::LogicalSize{static_cast<double>(config.width),
                                                       static_cast<double>(config.height)};
    if (!stage.regions) {
        stage.scene->SetViewport(viewport);
    }
    auto current = binding_values;
    for (const auto &[key, value] : bindings) {
        current.insert_or_assign(key, value);
    }

    if (stage.regions) {
        auto &prepared = *stage.region_preparation;
        if (owner_turn_nodes >= config.install_limits.nodes_per_turn ||
            std::chrono::steady_clock::now() >= owner_turn_deadline) {
            ++install_stats.budget_yields;
            return true;
        }
        if (!prepared.ValidationStarted(current)) {
            prepared.BeginValidation(*scene, current);
            ++owner_turn_nodes;
        }
        const auto before = prepared.CompletedWork();
        const bool ready = prepared.AdvanceValidation(
            *scene, config.install_limits.nodes_per_turn - owner_turn_nodes, owner_turn_deadline);
        owner_turn_nodes += prepared.CompletedWork() - before;
        if (!ready || std::chrono::steady_clock::now() >= owner_turn_deadline) {
            ++install_stats.budget_yields;
            return true;
        }
        if (!prepared.ValidationReady(*scene, current)) {
            stage.ResetCandidate();
            ++install_stats.budget_yields;
            return true;
        }
        auto next_images = stage.result_images;
        const auto old_images = scene_images;
        const auto old_ghost_images = ghost_pinned_images;
        if (!scene->CommitRegions(*stage.region_preparation, current, &failure)) {
            if (diagnostic) {
                *diagnostic = {runtime::LoadStage::Install, stage.units.front().prepared.Source(),
                               0, std::move(failure)};
            }
            return false;
        }

        std::set<std::uint64_t> next_ghost_images;
        scene->CollectExitGhostImages(next_ghost_images);

        // Retired CPU metadata is destruction-only and never renders again.
        // Image lifetime follows active/render owners, not deferred Scene metadata.
        // The following frame is published after the new region tree is ready.
        QueueRenderInvalidate(installed_ui);
        queued_frame.reset();
        scene_images.swap(next_images);
        ghost_pinned_images.swap(next_ghost_images);
        for (auto value : old_images) {
            if (!scene_images.contains(value) && !ghost_pinned_images.contains(value) &&
                !preloaded_images.contains(value)) {
                DropImage({value});
            }
        }
        for (auto value : old_ghost_images) {
            if (!scene_images.contains(value) && !ghost_pinned_images.contains(value) &&
                !preloaded_images.contains(value)) {
                DropImage({value});
            }
        }
    } else {
        if (!stage.scene->PrepareDetached(current, &failure)) {
            if (diagnostic) {
                *diagnostic = {runtime::LoadStage::Install, stage.units.front().prepared.Source(),
                               0, std::move(failure)};
            }
            return false;
        }
        if (!opened_once && !OpenWindow(diagnostic, stage.units.front().prepared.Source())) {
            return false;
        }
        CommitScene(stage.load, std::move(stage.scene), std::move(stage.result_images));
    }
    queued_frame.reset();
    PublishFramePacket();
    SyncAnimationSampling();
    QueueRenderUpdate(true);
    binding_values.swap(current);
    install.reset();
    install_state = runtime::UiInstallState::Committed;
    if (diagnostic) {
        *diagnostic = {};
    }
    return true;
}
} // namespace prism::sdk
