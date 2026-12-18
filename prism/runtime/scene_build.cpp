#include "scene_build_workflow_p.hpp"
#include "scene_contour_p.hpp"
#include "scene_p.hpp"
#include "scene_projected_input_p.hpp"

#include <array>
#include <stdexcept>
#include <utility>

namespace prism::runtime {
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

static const InteractionState *
FindProjectedState(const std::vector<std::pair<contracts::NodeId, InteractionState>> &states,
                   contracts::NodeId id)
{
    for (const auto &[node_id, state] : states) {
        if (node_id == id) {
            return &state;
        }
    }
    return nullptr;
}

FrameBuildWorkflow::FrameBuildWorkflow(const Scene &scene, Scene::BuildPreparation &work) noexcept
    : scene_(scene), work_(work)
{
}

std::size_t FrameBuildWorkflow::Advance(std::size_t budget,
                                        std::chrono::steady_clock::time_point deadline)
{
    static constexpr std::array<PhaseHandler, static_cast<std::size_t>(Phase::Done)> kHandlers = {
        &FrameBuildWorkflow::RunStart,         &FrameBuildWorkflow::RunCapture,
        &FrameBuildWorkflow::RunLayoutStart,   &FrameBuildWorkflow::RunLayout,
        &FrameBuildWorkflow::RunContours,      &FrameBuildWorkflow::RunAttachedContours,
        &FrameBuildWorkflow::RunFloating,      &FrameBuildWorkflow::RunInputGeometry,
        &FrameBuildWorkflow::RunPresentation,  &FrameBuildWorkflow::RunText,
        &FrameBuildWorkflow::RunInputSnapshot, &FrameBuildWorkflow::RunScrollOffsets,
        &FrameBuildWorkflow::RunScroll,        &FrameBuildWorkflow::RunSlider,
        &FrameBuildWorkflow::RunRenderStart,   &FrameBuildWorkflow::RunRender,
        &FrameBuildWorkflow::RunPaintStart,    &FrameBuildWorkflow::RunPaint,
    };

    std::size_t completed{};
    try {
        while (work_.phase != Phase::Done && !work_.stale && completed < budget &&
               std::chrono::steady_clock::now() < deadline) {
            if (work_.source != scene_.CaptureBuildSourceIdentity()) {
                work_.stale = true;
                break;
            }
            const auto handler = kHandlers[static_cast<std::size_t>(work_.phase)];
            const auto used = (this->*handler)(budget - completed, deadline);
            completed += used;
            if (!used) {
                break;
            }
        }
    } catch (...) {
        work_.failed = true;
        throw;
    }
    return completed;
}

std::size_t FrameBuildWorkflow::RunStart(std::size_t, std::chrono::steady_clock::time_point)
{
    if (!scene_.root_ || !work_.window || !scene_detail::ValidSize(scene_.viewport_)) {
        work_.empty_scene = true;
        work_.Next(Phase::Done);
        return 1;
    }
    if (!Has(scene_.dirty_, Dirty::Layout) && !Has(scene_.dirty_, Dirty::Paint)) {
        work_.input_only = true;
        work_.Next(Phase::InputSnapshot);
        return 1;
    }

    work_.layout_changed = Has(scene_.dirty_, Dirty::Layout);
    work_.snapshot.root = scene_.root_->id;
    if (scene_.theme_) {
        work_.snapshot.controls = scene_.theme_->controls;
    }
    work_.snapshot.nodes.reserve(scene_.nodes_.size());
    work_.Next(Phase::Capture);
    return 1;
}

std::size_t FrameBuildWorkflow::RunCapture(std::size_t, std::chrono::steady_clock::time_point)
{
    if (work_.cursor < scene_.nodes_.size()) {
        work_.snapshot.nodes.push_back(scene_.CaptureSnapshotNode(
            work_.cursor++,
            work_.layout_changed ? Scene::SnapshotMode::ForLayout : Scene::SnapshotMode::Resolved));
    } else {
        work_.Next(Phase::LayoutStart);
    }
    return 1;
}

std::size_t FrameBuildWorkflow::RunLayoutStart(std::size_t, std::chrono::steady_clock::time_point)
{
    scene_.ApplyPopupScrollOffsets(work_.snapshot);
    if (work_.layout_changed) {
        work_.layout = std::make_unique<LayoutWork>(work_.snapshot, scene_.viewport_);
        work_.Next(Phase::Layout);
    } else {
        work_.Next(Phase::Contours);
    }
    return 1;
}

std::size_t FrameBuildWorkflow::RunLayout(std::size_t budget,
                                          std::chrono::steady_clock::time_point deadline)
{
    const auto before = work_.layout->CompletedWork();
    const bool ready = work_.layout->Advance(scene_.shaper_, budget, deadline);
    const auto used = work_.layout->CompletedWork() - before;
    if (ready) {
        work_.layout.reset();
        work_.Next(Phase::Contours);
    }
    return used;
}

std::size_t FrameBuildWorkflow::RunContours(std::size_t, std::chrono::steady_clock::time_point)
{
    if (work_.cursor < work_.snapshot.nodes.size()) {
        PrepareSceneContour(work_.snapshot.nodes[work_.cursor++]);
    } else {
        work_.Next(Phase::AttachedContours);
    }
    return 1;
}

std::size_t FrameBuildWorkflow::RunAttachedContours(std::size_t,
                                                    std::chrono::steady_clock::time_point)
{
    if (work_.cursor < work_.snapshot.nodes.size()) {
        PrepareAttachedPanelContour(work_.snapshot, work_.snapshot.nodes[work_.cursor++]);
    } else {
        work_.Next(Phase::Floating);
    }
    return 1;
}

std::size_t FrameBuildWorkflow::RunFloating(std::size_t, std::chrono::steady_clock::time_point)
{
    if (const auto *popup = scene_.Find(scene_.active_popup_)) {
        const auto &item = work_.snapshot.Get(popup->id);
        if (item.bounds.width <= 0 || item.bounds.height <= 0) {
            work_.snapshot.Get(popup->id).style.visible = false;
            work_.close_popup_unavailable = true;
            work_.close_popup_token = popup->runtime.popup_token;
        }
    }
    if (const auto *tooltip = scene_.Find(scene_.active_tooltip_)) {
        const auto &item = work_.snapshot.Get(tooltip->id);
        if (!item.style.visible || item.bounds.width <= 0 || item.bounds.height <= 0) {
            work_.snapshot.Get(tooltip->id).style.visible = false;
            work_.hide_tooltip_unavailable = true;
            work_.hide_tooltip_node = tooltip->id;
        }
    }
    work_.Next(Phase::InputGeometry);
    return 1;
}

std::size_t FrameBuildWorkflow::RunInputGeometry(std::size_t, std::chrono::steady_clock::time_point)
{
    work_.native_root =
        work_.close_popup_unavailable ? contracts::NodeId{} : scene_.NativeSurfaceRoot();
    work_.separate_surface = !work_.close_popup_unavailable && scene_.HasPopupSurfacePresentation();
    if (work_.source.hit_geometry_dirty || work_.source.state_styles_dirty ||
        work_.close_popup_unavailable) {
        ProjectedInputEvaluator evaluator(scene_, work_);
        work_.projected_states = evaluator.Evaluate();
        work_.Next(Phase::Presentation);
    } else {
        work_.Next(Phase::Text);
    }
    return 1;
}

std::size_t FrameBuildWorkflow::RunPresentation(std::size_t, std::chrono::steady_clock::time_point)
{
    if (work_.cursor < work_.snapshot.nodes.size()) {
        auto &item = work_.snapshot.nodes[work_.cursor++];
        if (const auto *node = scene_.Find(item.id)) {
            const auto *projected = FindProjectedState(work_.projected_states, item.id);
            const auto next_state = projected ? *projected : scene_.State(item.id);
            if (item.interaction != next_state) {
                item.interaction = next_state;
                ++item.revision;
            }
            const auto *owner_projected =
                node->state_owner ? FindProjectedState(work_.projected_states, node->state_owner)
                                  : nullptr;
            const auto owner_state = owner_projected     ? *owner_projected
                                     : node->state_owner ? scene_.State(node->state_owner)
                                                         : InteractionState{};
            scene_.ApplyProjectedPresentation(*node, owner_state, item);
        }
    } else {
        work_.Next(Phase::Text);
    }
    return 1;
}

std::size_t FrameBuildWorkflow::RunText(std::size_t, std::chrono::steady_clock::time_point)
{
    if (work_.cursor < work_.snapshot.nodes.size()) {
        auto &item = work_.snapshot.nodes[work_.cursor++];
        if (const auto *node = scene_.Find(item.id);
            node && SnapshotVisible(work_.snapshot, item.id) &&
            (node->Content().kind == Kind::TextField || node->Content().kind == Kind::TextArea)) {
            if (auto update = scene_.ComputeTextVisual(*node, item)) {
                work_.text_updates.push_back(std::move(*update));
            }
        }
    } else {
        work_.Next(Phase::InputSnapshot);
    }
    return 1;
}

std::size_t FrameBuildWorkflow::RunInputSnapshot(std::size_t budget,
                                                 std::chrono::steady_clock::time_point deadline)
{
    if (!work_.input) {
        const bool input_dirty = work_.source.input_snapshot_dirty ||
                                 work_.source.hit_geometry_dirty || work_.layout_changed ||
                                 work_.close_popup_unavailable || work_.hide_tooltip_unavailable;
        const bool detached =
            !work_.close_popup_unavailable && scene_.HasPopupSurfacePresentation();
        const auto excluded =
            work_.close_popup_unavailable ? contracts::NodeId{} : scene_.NativeSurfaceRoot();
        work_.input = std::make_unique<Scene::InputSnapshotWork>(
            scene_, work_.input_only ? nullptr : &work_.snapshot,
            Scene::InputSnapshotWork::Options{input_dirty, work_.close_popup_unavailable,
                                              work_.hide_tooltip_unavailable, detached, excluded,
                                              false});
    }

    const auto before = work_.input->completed;
    const bool ready = work_.input->Advance(budget, deadline);
    const auto used = work_.input->completed - before;
    if (ready) {
        work_.prepared_input = work_.input->Take();
        work_.input.reset();
        work_.Next(work_.input_only ? Phase::Done : Phase::ScrollOffsets);
    }
    return used;
}

std::size_t FrameBuildWorkflow::RunScrollOffsets(std::size_t, std::chrono::steady_clock::time_point)
{
    scene_.ApplyPopupScrollOffsets(work_.snapshot);
    work_.Next(Phase::Scroll);
    return 1;
}

std::size_t FrameBuildWorkflow::RunScroll(std::size_t, std::chrono::steady_clock::time_point)
{
    if (work_.cursor < scene_.nodes_.size()) {
        scene_.ApplyScrollVisualsNode(work_.snapshot, scene_.nodes_[work_.cursor++]);
    } else {
        work_.Next(Phase::Slider);
    }
    return 1;
}

std::size_t FrameBuildWorkflow::RunSlider(std::size_t, std::chrono::steady_clock::time_point)
{
    if (work_.cursor < scene_.nodes_.size()) {
        scene_.ApplySliderVisualsNode(work_.snapshot, scene_.nodes_[work_.cursor++]);
    } else {
        work_.Next(Phase::RenderStart);
    }
    return 1;
}

std::size_t FrameBuildWorkflow::RunRenderStart(std::size_t, std::chrono::steady_clock::time_point)
{
    work_.native_root =
        work_.close_popup_unavailable ? contracts::NodeId{} : scene_.NativeSurfaceRoot();
    work_.separate_surface = !work_.close_popup_unavailable && scene_.HasPopupSurfacePresentation();
    work_.native_visible =
        work_.native_root ? work_.snapshot.Get(work_.native_root).style.visible : false;
    if (work_.separate_surface) {
        work_.snapshot.Get(work_.native_root).style.visible = false;
    }
    work_.previous_render_tree = scene_.render_tree_;
    work_.render =
        std::make_unique<RenderTreeBuildWork>(work_.snapshot, work_.previous_render_tree);
    work_.Next(Phase::Render);
    return 1;
}

std::size_t FrameBuildWorkflow::RunRender(std::size_t budget,
                                          std::chrono::steady_clock::time_point deadline)
{
    const auto before = work_.render->CompletedWork();
    const bool ready = work_.render->Advance(budget, deadline);
    const auto used = work_.render->CompletedWork() - before;
    if (ready) {
        work_.next = std::make_shared<RenderTree>(work_.render->Take());
        work_.render.reset();
        work_.Next(Phase::PaintStart);
    }
    return used;
}

std::size_t FrameBuildWorkflow::RunPaintStart(std::size_t, std::chrono::steady_clock::time_point)
{
    if (work_.separate_surface) {
        work_.snapshot.Get(work_.native_root).style.visible = work_.native_visible;
    }
    work_.paint_state = scene_.paint_state_ ? scene_.paint_state_ : MakePaintBuilderState();
    work_.next->paint_state = work_.paint_state;
    work_.paint = std::make_unique<DisplayListBuildWork>(*work_.next, work_.window, scene_.font_,
                                                         scene_.generation_ + 1);
    work_.Next(Phase::Paint);
    return 1;
}

std::size_t FrameBuildWorkflow::RunPaint(std::size_t budget,
                                         std::chrono::steady_clock::time_point deadline)
{
    const auto before = work_.paint->CompletedWork();
    const bool ready = work_.paint->Advance(budget, deadline);
    const auto used = work_.paint->CompletedWork() - before;
    if (ready) {
        work_.result = work_.paint->Take();
        work_.paint.reset();
        work_.Next(Phase::Done);
    }
    return used;
}

Scene::FrameBuildSourceIdentity Scene::CaptureBuildSourceIdentity() const noexcept
{
    FrameBuildSourceIdentity identity;
    identity.transaction_revision = transaction_revision_;
    identity.pixels_revision = pixels_revision_;
    identity.theme_generation = ThemeGeneration();
    identity.popup_epoch = popup_epoch_;
    identity.owner_modal_epoch = owner_modal_epoch_;
    identity.input_snapshot_version = input_snapshot_version_;
    identity.viewport = viewport_;
    identity.active_popup = active_popup_;
    identity.active_tooltip = active_tooltip_;
    identity.tooltip_anchor = tooltip_anchor_;
    identity.has_popup_presentation = HasPopupSurfacePresentation();
    if (popup_surface_adoption_) {
        identity.popup_adoption_identity = popup_surface_adoption_->identity;
    }
    identity.popup_parent_configure_generation = popup_parent_configure_generation_;
    identity.hit_geometry_dirty = hit_geometry_dirty_;
    identity.input_snapshot_dirty = input_snapshot_dirty_;
    identity.state_styles_dirty = state_styles_dirty_;
    identity.dirty = dirty_;
    return identity;
}

void Scene::BeginBuild(contracts::WindowId window)
{
    auto work = std::make_unique<BuildPreparation>();
    work->window = window;
    work->source = CaptureBuildSourceIdentity();
    build_preparation_ = std::move(work);
}

bool Scene::IsBuildCurrent() const noexcept
{
    return build_preparation_ && !build_preparation_->failed && !build_preparation_->stale &&
           build_preparation_->source == CaptureBuildSourceIdentity();
}

bool Scene::BuildReady() const noexcept
{
    return build_preparation_ && !build_preparation_->failed && !build_preparation_->stale &&
           build_preparation_->phase == BuildPreparation::Phase::Done;
}

bool Scene::BuildStale() const noexcept
{
    return build_preparation_ && !build_preparation_->failed &&
           (build_preparation_->stale ||
            build_preparation_->source != CaptureBuildSourceIdentity());
}

void Scene::CancelBuild() noexcept
{
    build_preparation_.reset();
}

std::size_t Scene::AdvanceBuild(std::size_t budget, std::chrono::steady_clock::time_point deadline)
{
    if (!build_preparation_ || build_preparation_->failed) {
        throw std::logic_error("Scene build is unavailable");
    }

    FrameBuildWorkflow workflow(*this, *build_preparation_);
    return workflow.Advance(budget, deadline);
}
} // namespace prism::runtime
