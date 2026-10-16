#include "client_application_p.hpp"
#include "prism/runtime/owner_task_panel.hpp"
#include <algorithm>
#include <chrono>

namespace prism::sdk {
namespace {
using Clock = std::chrono::steady_clock;

class InstallTurn {
public:
    explicit InstallTurn(runtime::UiInstallStats &stats) : stats_(stats)
    {
    }

    ~InstallTurn()
    {
        const auto elapsed =
            std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start_);
        stats_.max_turn_us =
            std::max(stats_.max_turn_us, static_cast<std::uint64_t>(elapsed.count()));
    }

private:
    runtime::UiInstallStats &stats_;
    Clock::time_point start_{Clock::now()};
};

bool Reject(runtime::LoadDiagnostic *diagnostic, const runtime::ComponentSource &source,
            std::string message, runtime::LoadStage stage = runtime::LoadStage::Install)
{
    if (diagnostic) {
        *diagnostic = {stage, source, 0, std::move(message)};
    }
    return false;
}

void CollectImages(StagedUiInstall &stage)
{
    std::set<runtime::ImageSourceKey> sources;
    for (const auto &unit : stage.units) {
        for (const auto &image : unit.prepared.Images()) {
            if (sources.insert(image.Key()).second) {
                stage.images.push_back({image});
            }
        }
    }
}

void CollectImageIds(const runtime::Blueprint &node, std::set<std::uint64_t> &images)
{
    for (const auto &property : node.properties) {
        if (property.id == runtime::DslProperty::Source) {
            if (const auto *id = std::get_if<contracts::ResourceId>(&property.value); id && *id) {
                images.insert(id->value);
            }
        }
    }
    for (const auto &child : node.children) {
        CollectImageIds(child, images);
    }
}
} // namespace

ClientApplication::Impl::~Impl() = default;

void ClientApplication::Impl::DiscardInstall(runtime::UiInstallState state)
{
    if (install) {
        for (auto value : install->owned_images) {
            if (!scene_images.contains(value) && !preloaded_images.contains(value)) {
                DropImage({value});
            }
        }
        install.reset();
    }
    install_state = state;
}

bool ClientApplication::StartPreparedInstall(runtime::UiLoadId load,
                                             const runtime::PreparedComponent &prepared,
                                             runtime::LoadDiagnostic *diagnostic)
{
    auto &app = *impl_;
    const auto source = prepared ? prepared.Source() : runtime::ComponentSource{};
    if (!prepared || !app.ui_load.Current(load) || app.failed || app.closed ||
        app.installed_ui == load || !app.shaper.Ready() || !app.commands.Ready() ||
        app.config.app_id.empty()) {
        return Reject(diagnostic, source, "Cannot stage this critical UI load");
    }
    if (app.install) {
        return Reject(diagnostic, source, "A UI installation is already pending");
    }
    const auto &limits = app.config.install_limits;
    if (!limits.nodes_per_turn || !limits.images_per_turn || !limits.upload_bytes_per_turn ||
        limits.cpu_per_turn.count() <= 0) {
        return Reject(diagnostic, source, "UI installation limits must be positive");
    }

    auto next = std::make_unique<StagedUiInstall>();
    next->load = load;
    next->units.push_back({{}, prepared});
    CollectImages(*next);
    app.install = std::move(next);
    app.install_state = runtime::UiInstallState::Pending;
    if (diagnostic) {
        *diagnostic = {};
    }
    return true;
}

bool ClientApplication::StartRegionInstall(runtime::UiLoadId load,
                                           std::span<const runtime::PreparedRegion> regions,
                                           runtime::LoadDiagnostic *diagnostic)
{
    auto &app = *impl_;
    if (!app.scene || !app.opened_once || !app.ui_load.Current(load) || app.installed_ui != load ||
        app.failed || app.closed || app.install || regions.empty()) {
        return Reject(diagnostic, {}, "Cannot stage this region batch");
    }
    const auto &limits = app.config.install_limits;
    if (!limits.nodes_per_turn || !limits.images_per_turn || !limits.upload_bytes_per_turn ||
        limits.cpu_per_turn.count() <= 0) {
        return Reject(diagnostic, {}, "UI installation limits must be positive");
    }

    auto next = std::make_unique<StagedUiInstall>();
    next->load = load;
    next->regions = true;
    std::set<std::string> names;
    for (const auto &region : regions) {
        if (!region.prepared || region.region.empty() || !names.insert(region.region).second) {
            return Reject(diagnostic,
                          region.prepared ? region.prepared.Source() : runtime::ComponentSource{},
                          "Invalid or repeated prepared region");
        }
        next->units.push_back({region.region, region.prepared});
    }
    CollectImages(*next);
    app.install = std::move(next);
    app.install_state = runtime::UiInstallState::Pending;
    if (diagnostic) {
        *diagnostic = {};
    }
    return true;
}

bool ClientApplication::UiInstallPending() const noexcept
{
    return impl_->install != nullptr;
}

bool ClientApplication::UiInstallNeedsWork() const noexcept
{
    const auto &app = *impl_;
    if (!app.install) {
        return false;
    }
    const auto &stage = *app.install;
    if (stage.requested != stage.images.size()) {
        return true;
    }
    for (const auto &image : stage.images) {
        const auto state = app.resources.State(image.id);
        if (state == runtime::ImageState::Loading) {
            return false;
        }
        if (state == runtime::ImageState::Failed) {
            return true;
        }
    }
    if (stage.registered != stage.images.size()) {
        return true;
    }
    if (app.ui_configure_count) {
        for (const auto &image : stage.images) {
            const auto uploaded = app.uploaded_image_versions.find(image.id.value);
            if (uploaded == app.uploaded_image_versions.end() ||
                uploaded->second != app.resources.Generation(image.id)) {
                return false;
            }
        }
    }
    return !stage.regions || app.ui_configure_count;
}

runtime::UiInstallStats ClientApplication::GetUiInstallStats() const noexcept
{
    return impl_->install_stats;
}

runtime::UiInstallState ClientApplication::AdvanceUiInstall(const runtime::BindingValues &bindings,
                                                            runtime::LoadDiagnostic *diagnostic)
{
    auto &app = *impl_;
    if (diagnostic) {
        *diagnostic = {};
    }
    if (!app.install) {
        return app.install_state;
    }
    if (!app.ui_load.Current(app.install->load) || app.closed || app.failed) {
        Reject(diagnostic, app.install->units.front().prepared.Source(), "UI staging cancelled",
               runtime::LoadStage::Cancelled);
        app.DiscardInstall(runtime::UiInstallState::Cancelled);
        return app.install_state;
    }

    InstallTurn turn(app.install_stats);
    if (!app.ui_work_turn_explicit) {
        app.ResetUiWorkBudget();
    }
    app.install_advanced_since_pump = true;
    auto &stage = *app.install;
    try {
        for (const auto &[name, value] : bindings) {
            if (runtime::IsOwnerTaskReservedName(name) ||
                runtime::IsOwnerFeedbackReservedName(name)) {
                throw std::invalid_argument(
                    "Reserved owner task binding in application projection");
            }
        }
        app.PollResources();
        if (app.failed || !app.install) {
            Reject(diagnostic, {}, "Live resource failure cancelled UI staging",
                   runtime::LoadStage::Cancelled);
            return app.install_state;
        }
        if ((stage.construction || stage.scene || stage.region_preparation) &&
            (stage.constructed_theme != app.theme ||
             (stage.regions && stage.transaction_revision != app.scene->TransactionRevision()))) {
            stage.ResetCandidate();
        }
        if (stage.requested < stage.images.size()) {
            app.EnsureUiWorkBudget();
        }
        while (stage.requested < stage.images.size() &&
               app.owner_turn_requests < app.config.install_limits.images_per_turn &&
               Clock::now() < app.owner_turn_deadline) {
            auto &image = stage.images[stage.requested++];
            image.id = app.RequestImage(stage.owned_images, image.source);
            stage.image_ids.emplace(image.source.Key(), image.id);
            ++app.owner_turn_requests;
        }
        if (stage.requested != stage.images.size()) {
            ++app.install_stats.budget_yields;
            return runtime::UiInstallState::Pending;
        }
        for (const auto &image : stage.images) {
            const auto state = app.resources.State(image.id);
            if (state == runtime::ImageState::Failed) {
                throw runtime::LoadFailure(runtime::ImageLinkDiagnostic(
                    image.source, stage.units.front().prepared.Source(),
                    "Required staged image is unavailable: " + image.source.uri));
            }
            if (state == runtime::ImageState::Loading) {
                return runtime::UiInstallState::Pending;
            }
        }

        if (stage.registered < stage.images.size()) {
            app.EnsureUiWorkBudget();
        }
        while (stage.registered < stage.images.size() &&
               app.owner_turn_registrations < app.config.install_limits.images_per_turn &&
               Clock::now() < app.owner_turn_deadline) {
            auto &image = stage.images[stage.registered++];
            if (!app.RegisterImage(image.id)) {
                throw std::runtime_error("Staged image registration failed");
            }
            image.registered = true;
        }
        if (stage.registered != stage.images.size()) {
            ++app.install_stats.budget_yields;
            return runtime::UiInstallState::Pending;
        }

        if (app.ui_configure_count && !stage.images.empty()) {
            for (auto &image : stage.images) {
                const auto uploaded = app.uploaded_image_versions.find(image.id.value);
                image.uploaded = uploaded != app.uploaded_image_versions.end() &&
                                 uploaded->second == app.resources.Generation(image.id);
                if (!image.uploaded) {
                    ++app.install_stats.budget_yields;
                    return runtime::UiInstallState::Pending;
                }
            }
        }

        // Waiting for an upload acknowledgement is not runnable owner work.
        // Begin a construction budget only after those acknowledgements arrive.
        app.EnsureUiWorkBudget();
        const auto deadline = app.owner_turn_deadline;
        if (Clock::now() >= deadline) {
            ++app.install_stats.budget_yields;
            return runtime::UiInstallState::Pending;
        }
        if (!stage.construction && !stage.scene && !stage.region_preparation) {
            if (stage.updates.empty()) {
                for (const auto &unit : stage.units) {
                    auto content = runtime::LinkComponent(
                        unit.prepared, std::bind_front(&StagedUiInstall::Resolve, &stage));
                    runtime::ValidateOwnerTaskApplication(content);
                    runtime::ValidateOwnerFeedbackApplication(content);
                    if ((runtime::IsOwnerTaskReservedName(unit.region) ||
                         runtime::IsOwnerFeedbackReservedName(unit.region))) {
                        throw std::invalid_argument(
                            "Cannot install an application region in the task namespace");
                    }
                    stage.updates.push_back({unit.region, std::move(content)});
                }
            }
            stage.transaction_revision = stage.regions ? app.scene->TransactionRevision() : 0;
            stage.constructed_theme = app.theme;
            auto initial_models = app.binding_values;
            for (const auto &[name, value] : bindings) {
                initial_models.insert_or_assign(name, value);
            }
            stage.result_images.clear();
            if (stage.regions) {
                stage.region_preparation = app.scene->PrepareRegions(stage.updates, initial_models);
            } else {
                auto blueprint = std::move(stage.updates.front().content);
                if (app.owner_task_panel_template || app.owner_file_panel_template ||
                    app.owner_feedback_panel_template) {
                    blueprint = app.ComposeOwnerPanels(std::move(blueprint));
                }
                CollectImageIds(blueprint, stage.result_images);
                stage.construction = std::make_unique<runtime::SceneConstruction>(
                    std::move(blueprint), std::bind_front(&Impl::ShapeText, &app),
                    app.shaper.FontId(), app.theme, std::move(initial_models));
            }
        }
        if (stage.region_preparation && !stage.region_preparation->Ready()) {
            if (app.owner_turn_nodes >= app.config.install_limits.nodes_per_turn) {
                ++app.install_stats.budget_yields;
                return runtime::UiInstallState::Pending;
            }
            const auto before = stage.region_preparation->ConstructedNodes();
            const auto work_before = stage.region_preparation->CompletedWork();
            const bool ready = app.scene->AdvanceRegions(
                *stage.region_preparation,
                app.config.install_limits.nodes_per_turn - app.owner_turn_nodes, deadline);
            const auto constructed = stage.region_preparation->ConstructedNodes() - before;
            app.owner_turn_nodes += stage.region_preparation->CompletedWork() - work_before;
            app.install_stats.nodes += constructed;
            if (!ready) {
                ++app.install_stats.budget_yields;
                return runtime::UiInstallState::Pending;
            }
            stage.result_images = stage.region_preparation->ReferencedImages();
            for (auto value : stage.result_images) {
                stage.candidate_images.push_back({value});
            }
        }
        if (stage.construction) {
            if (app.owner_turn_nodes >= app.config.install_limits.nodes_per_turn) {
                ++app.install_stats.budget_yields;
                return runtime::UiInstallState::Pending;
            }
            const auto before = stage.construction->ConstructedNodes();
            const bool ready = stage.construction->Advance(
                app.config.install_limits.nodes_per_turn - app.owner_turn_nodes, deadline);
            const auto constructed = stage.construction->ConstructedNodes() - before;
            app.install_stats.nodes += constructed;
            app.owner_turn_nodes += constructed;
            if (!ready) {
                ++app.install_stats.budget_yields;
                return runtime::UiInstallState::Pending;
            }
            stage.scene = stage.construction->TakeScene();
            stage.construction.reset();
            if (!stage.regions &&
                (app.owner_task_panel_template || app.owner_file_panel_template ||
                 app.owner_feedback_panel_template) &&
                (runtime::HasOwnerTaskPanel(*stage.scene) ||
                 runtime::HasOwnerFeedbackPanel(*stage.scene))) {
                for (const auto &[key, value] : app.OwnerPanelDefaults()) {
                    stage.scene->SetBinding(key, value);
                }
            }
            for (auto value : stage.result_images) {
                stage.candidate_images.push_back({value});
            }
        }
        while (stage.candidate_images_ready < stage.candidate_images.size() &&
               app.owner_turn_image_ready < app.config.install_limits.images_per_turn &&
               Clock::now() < deadline) {
            const auto id = stage.candidate_images[stage.candidate_images_ready++];
            if (const auto *image = app.resources.Get(id)) {
                const contracts::LogicalSize size{static_cast<double>(image->width),
                                                  static_cast<double>(image->height)};
                if (stage.regions) {
                    stage.region_preparation->ImageReady(*app.scene, id, size);
                } else {
                    stage.scene->ImageReady(id, size);
                }
            }
            ++app.owner_turn_image_ready;
        }
        if (stage.candidate_images_ready != stage.candidate_images.size() ||
            Clock::now() >= deadline) {
            ++app.install_stats.budget_yields;
            return runtime::UiInstallState::Pending;
        }
        if (!app.CommitInstall(bindings, diagnostic)) {
            app.DiscardInstall(runtime::UiInstallState::Failed);
            if (!app.opened_once && app.worker_generation) {
                app.ResetRenderBridge();
            }
        }
        return app.install_state;
    } catch (const runtime::LoadFailure &error) {
        if (diagnostic) {
            *diagnostic = error.Diagnostic();
        }
    } catch (const std::exception &error) {
        Reject(diagnostic, stage.units.front().prepared.Source(), error.what());
    }
    if (app.opened_once && !app.scene) {
        app.QueueStopRenderWorker();
        app.ui_metrics = {};
        app.ui_configure_count = 0;
        app.opened_once = false;
    }
    app.DiscardInstall(runtime::UiInstallState::Failed);
    if (!app.opened_once && app.worker_generation) {
        app.CloseRenderWorker();
        app.ResetRenderBridge();
    }
    return app.install_state;
}
} // namespace prism::sdk
