#include "scene_build_p.hpp"
#include "scene_contour_p.hpp"
#include "scene_p.hpp"
#include <stdexcept>

namespace prism::runtime {
void Scene::BeginBuild(contracts::WindowId window)
{
    auto work = std::make_unique<BuildPreparation>();
    work->window = window;
    build_preparation_ = std::move(work);
}

bool Scene::BuildReady() const noexcept
{
    return build_preparation_ && !build_preparation_->failed &&
           build_preparation_->phase == BuildPreparation::Phase::Done;
}

std::optional<contracts::DisplayList> Scene::TakeBuild()
{
    if (!BuildReady()) {
        throw std::logic_error("Scene build is not ready");
    }
    auto result = std::move(build_preparation_->result);
    build_preparation_.reset();
    return result;
}

std::size_t Scene::AdvanceBuild(std::size_t budget, std::chrono::steady_clock::time_point deadline)
{
    if (!build_preparation_ || build_preparation_->failed) {
        throw std::logic_error("Scene build is unavailable");
    }
    auto &work = *build_preparation_;
    using Phase = BuildPreparation::Phase;
    std::size_t completed{};
    try {
        while (!BuildReady() && completed < budget && std::chrono::steady_clock::now() < deadline) {
            if (work.phase == Phase::InputSnapshot) {
                if (!work.input) {
                    work.input = std::make_unique<InputSnapshotWork>(*this);
                }
                const auto before = work.input->completed;
                const bool ready = work.input->Advance(budget - completed, deadline);
                completed += work.input->completed - before;
                if (!ready) {
                    break;
                }
                work.Next(work.input_only ? Phase::Done : Phase::ScrollOffsets);
            } else if (work.phase == Phase::Layout) {
                const auto before = work.layout->CompletedWork();
                const bool ready = work.layout->Advance(shaper_, budget - completed, deadline);
                completed += work.layout->CompletedWork() - before;
                if (!ready) {
                    break;
                }
                work.Next(Phase::Contours);
            } else if (work.phase == Phase::Render) {
                const auto before = work.render->CompletedWork();
                const bool ready = work.render->Advance(budget - completed, deadline);
                completed += work.render->CompletedWork() - before;
                if (!ready) {
                    break;
                }
                work.next = std::make_unique<RenderTree>(work.render->Take());
                work.Next(Phase::PaintStart);
            } else if (work.phase == Phase::Paint) {
                const auto before = work.paint->CompletedWork();
                const bool ready = work.paint->Advance(budget - completed, deadline);
                completed += work.paint->CompletedWork() - before;
                if (!ready) {
                    break;
                }
                work.result = work.paint->Take();
                work.Next(Phase::Publish);
            } else {
                StepBuild();
                ++completed;
            }
        }
    } catch (...) {
        work.failed = true;
        throw;
    }
    return completed;
}

void Scene::StepBuild()
{
    auto &work = *build_preparation_;
    auto &snapshot = work.snapshot;
    using Phase = BuildPreparation::Phase;
    switch (work.phase) {
    case Phase::Start:
        ReconcileTooltipAvailability();
        ReconcileOwnerModal();
        ReconcilePopup();
        ResolveInteractionStyles();
        ++build_calls_;
        if (!root_ || !work.window || !scene_detail::ValidSize(viewport_)) {
            work.Next(Phase::Done);
            break;
        }
        input_snapshot_dirty_ = input_snapshot_dirty_ || hit_geometry_dirty_;
        if (!Has(dirty_, Dirty::Layout) && !Has(dirty_, Dirty::Paint)) {
            work.input_only = true;
            work.Next(Phase::InputSnapshot);
            break;
        }
        if (hit_geometry_dirty_) {
            PrepareInputGeometry();
        }
        work.layout_changed = Has(dirty_, Dirty::Layout);
        snapshot.root = root_->id;
        if (theme_) {
            snapshot.controls = theme_->controls;
        }
        snapshot.nodes.reserve(nodes_.size());
        work.Next(Phase::Capture);
        break;
    case Phase::Capture:
        if (work.cursor < nodes_.size()) {
            snapshot.nodes.push_back(
                CaptureSnapshotNode(work.cursor++, work.layout_changed ? SnapshotMode::ForLayout
                                                                       : SnapshotMode::Resolved));
        } else {
            work.Next(Phase::LayoutStart);
        }
        break;
    case Phase::LayoutStart:
        ApplyPopupScrollOffsets(snapshot);
        if (work.layout_changed) {
            work.layout = std::make_unique<LayoutWork>(snapshot, viewport_);
            work.Next(Phase::Layout);
        } else {
            work.Next(Phase::Contours);
        }
        break;
    case Phase::Contours:
        if (work.cursor < snapshot.nodes.size()) {
            PrepareSceneContour(snapshot.nodes[work.cursor++]);
        } else {
            work.Next(Phase::AttachedContours);
        }
        break;
    case Phase::AttachedContours:
        if (work.cursor < snapshot.nodes.size()) {
            PrepareAttachedPanelContour(snapshot, snapshot.nodes[work.cursor++]);
        } else {
            work.Next(Phase::Apply);
        }
        break;
    case Phase::Apply:
        if (work.cursor < snapshot.nodes.size()) {
            const auto &item = snapshot.nodes[work.cursor++];
            if (work.layout_changed) {
                ApplyResolvedLayoutNode(item);
            }
            if (!item.id) {
                break;
            }
            const auto *node = Find(item.id);
            const auto &content = node->Content();
            if (content.contour != item.contour ||
                content.contour_request != item.contour_request ||
                content.contour_prepared != item.contour_prepared ||
                content.popup_placement != item.popup_placement) {
                auto &changed = EditNode(item.id)->EditContent();
                changed.contour = item.contour;
                changed.contour_request = item.contour_request;
                changed.contour_prepared = item.contour_prepared;
                changed.popup_placement = item.popup_placement;
            }
        } else {
            if (work.layout_changed) {
                ++layout_count_;
                input_dirty_ = true;
            }
            work.Next(Phase::Floating);
        }
        break;
    case Phase::Floating:
        if (const auto *popup = Find(active_popup_);
            popup && (popup->layout.bounds.width <= 0 || popup->layout.bounds.height <= 0)) {
            snapshot.Get(popup->id).style.visible = false;
            ClosePopup(PopupCloseReason::Unavailable);
        }
        if (const auto *tooltip = Find(active_tooltip_);
            tooltip && (!snapshot.Get(tooltip->id).style.visible ||
                        tooltip->layout.bounds.width <= 0 || tooltip->layout.bounds.height <= 0)) {
            snapshot.Get(tooltip->id).style.visible = false;
            HideTooltip(true);
        }
        work.Next(Phase::InputGeometry);
        break;
    case Phase::InputGeometry:
        if (hit_geometry_dirty_) {
            RefreshInputGeometry();
            ResolveInteractionStyles();
            hit_geometry_dirty_ = false;
            work.Next(Phase::Presentation);
        } else {
            work.Next(Phase::Text);
        }
        break;
    case Phase::Presentation:
        if (work.cursor < snapshot.nodes.size()) {
            auto &item = snapshot.nodes[work.cursor++];
            if (const auto *node = Find(item.id)) {
                item.interaction = State(item.id);
                item.revision = node->revision;
                ApplyPresentation(*node, item);
            }
        } else {
            work.Next(Phase::Text);
        }
        break;
    case Phase::Text:
        if (work.cursor < snapshot.nodes.size()) {
            auto &item = snapshot.nodes[work.cursor++];
            if (auto *node = Find(item.id); node && IsVisible(*node) &&
                                            (node->Content().kind == Kind::TextField ||
                                             node->Content().kind == Kind::TextArea)) {
                PrepareTextVisual(*node, item);
            }
        } else {
            work.Next(Phase::InputSnapshot);
        }
        break;

    case Phase::ScrollOffsets:
        ApplyPopupScrollOffsets(snapshot);
        work.Next(Phase::Scroll);
        break;
    case Phase::Scroll:
        if (work.cursor < nodes_.size()) {
            ApplyScrollVisualsNode(snapshot, nodes_[work.cursor++]);
        } else {
            work.Next(Phase::Slider);
        }
        break;
    case Phase::Slider:
        if (work.cursor < nodes_.size()) {
            ApplySliderVisualsNode(snapshot, nodes_[work.cursor++]);
        } else {
            work.Next(Phase::RenderStart);
        }
        break;
    case Phase::RenderStart:
        work.native_root = NativeSurfaceRoot();
        work.separate_surface = HasPopupSurfacePresentation();
        work.native_visible =
            work.native_root ? snapshot.Get(work.native_root).style.visible : false;
        if (work.separate_surface) {
            snapshot.Get(work.native_root).style.visible = false;
        }
        work.render = std::make_unique<RenderTreeBuildWork>(snapshot, render_tree_.get());
        work.Next(Phase::Render);
        break;
    case Phase::PaintStart:
        if (work.separate_surface) {
            snapshot.Get(work.native_root).style.visible = work.native_visible;
        }
        if (!paint_state_) {
            paint_state_ = MakePaintBuilderState();
        }
        work.next->paint_state = paint_state_;
        work.paint =
            std::make_unique<DisplayListBuildWork>(*work.next, work.window, font_, generation_ + 1);
        work.Next(Phase::Paint);
        break;
    case Phase::Publish:
        popup_snapshot_ = work.native_root
                              ? std::make_shared<const SceneSnapshot>(std::move(snapshot))
                              : std::shared_ptr<const SceneSnapshot>{};
        render_tree_ = std::move(work.next);
        popup_surface_source_.reset();
        popup_snapshot_window_ = work.window;
        popup_snapshot_revision_ = transaction_revision_;
        popup_snapshot_pixels_revision_ = pixels_revision_;
        ++generation_;
        dirty_ = Has(dirty_, Dirty::Composite) ? Dirty::Composite : Dirty::None;
        work.Next(Phase::Done);
        break;
    case Phase::InputSnapshot:
    case Phase::Layout:
    case Phase::Render:
    case Phase::Paint:
    case Phase::Done:
        break;
    }
}
} // namespace prism::runtime
