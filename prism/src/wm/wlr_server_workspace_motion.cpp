#include "wlr_server_internal.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

namespace prism::wm {
namespace {

constexpr std::string_view kWorkspaceSwitchMotion = "workspace.switch";
constexpr std::string_view kWorkspaceSlideChoreography = "workspace.slide";
constexpr std::size_t kMaxWorkspaceProjections = 8;

struct WorkspaceMotionConfig {
    contracts::MotionTransition transition{};
    contracts::MotionPose2D slide_pose{};
};

std::optional<WorkspaceMotionConfig> ResolveWorkspaceMotion(const contracts::ThemeSnapshot *theme)
{
    if (!theme || contracts::IsReducedMotion(theme->motion)) {
        return std::nullopt;
    }
    const auto *transition = contracts::FindMotion(theme->motion, kWorkspaceSwitchMotion);
    const auto *choreo = contracts::FindChoreography(theme->motion, kWorkspaceSlideChoreography);
    if (!transition || !choreo || contracts::IsInstantTransition(*transition)) {
        return std::nullopt;
    }
    return WorkspaceMotionConfig{*transition, choreo->enter_pose};
}

double WorkspaceOutputScale(wlr_output_layout *layout,
                            const std::vector<std::unique_ptr<WlrOutput>> &outputs,
                            const WlrXdgView &view) noexcept
{
    const double cx = static_cast<double>(view.x) + static_cast<double>(view.width) * 0.5;
    const double cy = static_cast<double>(view.y) + static_cast<double>(view.height) * 0.5;
    if (layout) {
        if (auto *out = wlr_output_layout_output_at(layout, cx, cy); out && out->enabled) {
            return std::clamp<double>(out->scale, 1.0, 4.0);
        }
    }
    for (const auto &item : outputs) {
        if (item && item->wlr_output && item->wlr_output->enabled) {
            return std::clamp<double>(item->wlr_output->scale, 1.0, 4.0);
        }
    }
    return 1.0;
}

SurfaceProjectionPose MakeRestingPose(const contracts::MotionPose2D &base) noexcept
{
    SurfaceProjectionPose pose{};
    pose.plane = base;
    pose.plane.translate_x = 0.0;
    pose.plane.translate_y = 0.0;
    pose.plane.scale = 1.0;
    pose.plane.opacity = 1.0;
    return pose;
}

SurfaceProjectionPose MakeSlidePose(const contracts::MotionPose2D &base, double signed_dx) noexcept
{
    SurfaceProjectionPose pose{};
    pose.plane = base;
    pose.plane.translate_x = signed_dx;
    return pose;
}

} // namespace

bool WlrServer::HasActiveProjections() const noexcept
{
    return !window_projections_.empty() || !dialog_exits_.empty() || !popup_projections_.empty() ||
           !popup_exits_.empty() || !workspace_enters_.empty() || !workspace_exits_.empty();
}

void WlrServer::UpdateDirectScanout() noexcept
{
    if (scene_) {
        scene_->direct_scanout = !HasActiveProjections() && config_.scanout == ScanoutPolicy::Auto;
    }
}

void WlrServer::ClearWorkspaceTransitions()
{
    workspace_exits_.clear();
    workspace_enters_.clear();
    UpdateDirectScanout();
}

void WlrServer::DropWorkspaceViewTransition(WlrXdgView *view)
{
    if (!view) {
        return;
    }
    if (workspace_enters_.erase(view) > 0) {
        UpdateDirectScanout();
    }
}

void WlrServer::RestoreWorkspaceTransitionNatives()
{
    for (auto &[view, projection] : workspace_enters_) {
        projection->RestoreNative();
    }
}

bool WlrServer::WorkspaceTransitionsNeedFrame() const noexcept
{
    for (const auto &[view, projection] : workspace_enters_) {
        if (projection->NeedsFrame()) {
            return true;
        }
    }
    for (const auto &exit : workspace_exits_) {
        if (exit.projection->NeedsFrame()) {
            return true;
        }
    }
    return false;
}

int WlrServer::CaptureWorkspaceExitTransition()
{
    if (!compositor_) {
        return 0;
    }

    const auto &engine = compositor_->GetTreeEngine();
    const auto active = engine.GetActiveWorkspace();
    if (!active) {
        return 0;
    }

    const auto &workspaces = engine.GetWorkspaces();
    std::size_t new_index = 0;
    std::optional<std::size_t> old_index;
    for (std::size_t i = 0; i < workspaces.size(); ++i) {
        if (workspaces[i] == active) {
            new_index = i;
        }
        if (workspaces[i] && workspaces[i]->GetNodeId() == last_active_workspace_id_) {
            old_index = i;
        }
    }

    const std::uint64_t new_id = active->GetNodeId();
    if (last_active_workspace_id_ == 0U) {
        last_active_workspace_id_ = new_id;
        last_active_workspace_index_ = new_index;
        return 0;
    }
    if (new_id == last_active_workspace_id_) {
        last_active_workspace_index_ = new_index;
        return 0;
    }

    int direction = 1;
    if (old_index) {
        direction = (new_index >= *old_index) ? 1 : -1;
    } else {
        direction = (new_index > last_active_workspace_index_) ? 1 : -1;
    }
    last_active_workspace_id_ = new_id;
    last_active_workspace_index_ = new_index;

    const auto motion = ResolveWorkspaceMotion(theme_snapshot_.get());
    workspace_exits_.clear();
    if (!motion || outputs_.empty()) {
        workspace_enters_.clear();
        UpdateDirectScanout();
        return 0;
    }

    const double stage_scale =
        (overview_active_ && overview_stage_bounds_.width > 0.0 && PrimaryLogicalBounds().width > 0)
            ? std::clamp(overview_stage_bounds_.width / PrimaryLogicalBounds().width, 0.35, 1.0)
            : 1.0;
    const double slide_dx = std::abs(motion->slide_pose.translate_x) * stage_scale;
    const auto resting = MakeRestingPose(motion->slide_pose);
    const auto exit_pose =
        MakeSlidePose(motion->slide_pose, -static_cast<double>(direction) * slide_dx);

    auto active_enters = std::move(workspace_enters_);
    workspace_enters_.clear();

    std::size_t captured = 0;
    for (const auto &item : xdg_views_) {
        if (captured >= kMaxWorkspaceProjections) {
            break;
        }
        auto *view = item.get();
        if (!view || !view->mapped || !view->visible || view->shell_role || !view->managed ||
            view->dialog) {
            continue;
        }
        const auto node = engine.FindViewForWindow(view->managed);
        if (node && node->GetWorkspace() == active) {
            continue;
        }

        if (auto it = active_enters.find(view); it != active_enters.end()) {
            auto projection = std::move(it->second);
            active_enters.erase(it);
            projection->Freeze();
            if (projection->Retarget(exit_pose, motion->transition)) {
                workspace_exits_.push_back({std::move(projection)});
                ++captured;
            }
            continue;
        }

        if (window_projections_.contains(view)) {
            continue;
        }

        std::optional<contracts::LogicalRect> bounds_override;
        if (overview_active_) {
            if (const auto *geom = FindOverviewGeometry(view)) {
                bounds_override = geom->Submitted();
            }
        }
        const double scale = WorkspaceOutputScale(output_layout_, outputs_, *view);
        auto projection = std::make_unique<SurfaceProjection>(
            renderer_, offscreen_allocator_ ? offscreen_allocator_ : allocator_, scale);
        if (projection->StartViewExit(view, surface_effects_.get(), resting, exit_pose,
                                      motion->transition, bounds_override)) {
            workspace_exits_.push_back({std::move(projection)});
            ++captured;
        }
    }

    UpdateDirectScanout();
    return direction;
}

void WlrServer::StartWorkspaceEnterTransition(int direction)
{
    if (direction == 0 || overview_active_ || !compositor_ || outputs_.empty()) {
        return;
    }

    const auto motion = ResolveWorkspaceMotion(theme_snapshot_.get());
    if (!motion || group_geometry_ || HasSurfaceGeometries()) {
        return;
    }

    const auto &engine = compositor_->GetTreeEngine();
    const auto active = engine.GetActiveWorkspace();
    if (!active) {
        return;
    }

    const double slide_dx = std::abs(motion->slide_pose.translate_x);
    const auto enter_pose =
        MakeSlidePose(motion->slide_pose, static_cast<double>(direction) * slide_dx);
    const auto resting = MakeRestingPose(motion->slide_pose);

    std::size_t started = 0;
    for (const auto &item : xdg_views_) {
        if (started >= kMaxWorkspaceProjections) {
            break;
        }
        auto *view = item.get();
        if (!view || !view->mapped || !view->visible || view->shell_role || !view->managed ||
            view->dialog || window_projections_.contains(view) ||
            workspace_enters_.contains(view)) {
            continue;
        }
        const auto node = engine.FindViewForWindow(view->managed);
        if (!node || node->GetWorkspace() != active) {
            continue;
        }

        const double scale = WorkspaceOutputScale(output_layout_, outputs_, *view);
        auto projection = std::make_unique<SurfaceProjection>(
            renderer_, offscreen_allocator_ ? offscreen_allocator_ : allocator_, scale);
        if (projection->Start(view, surface_effects_.get(), enter_pose, resting,
                              motion->transition)) {
            workspace_enters_.emplace(view, std::move(projection));
            ++started;
        }
    }

    UpdateDirectScanout();
}

void WlrServer::PrepareWorkspaceTransitions()
{
    if (!theme_snapshot_ || contracts::IsReducedMotion(theme_snapshot_->motion) ||
        outputs_.empty()) {
        ClearWorkspaceTransitions();
        return;
    }
    if (workspace_theme_generation_ == 0U) {
        workspace_theme_generation_ = theme_snapshot_->generation;
    } else if (workspace_theme_generation_ != theme_snapshot_->generation) {
        ClearWorkspaceTransitions();
        workspace_theme_generation_ = theme_snapshot_->generation;
        return;
    }

    for (auto it = workspace_enters_.begin(); it != workspace_enters_.end();) {
        if (!it->second->Prepare(surface_effects_.get())) {
            it = workspace_enters_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = workspace_exits_.begin(); it != workspace_exits_.end();) {
        if (!it->projection->Prepare(surface_effects_.get())) {
            it = workspace_exits_.erase(it);
        } else {
            ++it;
        }
    }
}

void WlrServer::SubmitWorkspaceTransitions(bool success)
{
    bool finished_any = false;
    for (auto it = workspace_enters_.begin(); it != workspace_enters_.end();) {
        if (it->second->SubmittedFrame(success)) {
            it = workspace_enters_.erase(it);
            finished_any = true;
        } else {
            ++it;
        }
    }
    std::erase_if(workspace_exits_, [success](WorkspaceExit &exit) {
        return exit.projection->SubmittedFrame(success);
    });
    if (finished_any) {
        InvalidateEffects();
    }
    UpdateDirectScanout();
}

} // namespace prism::wm
