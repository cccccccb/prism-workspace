#include "prism/ipc/wm_messages.hpp"
#include "wlr_server_internal.hpp"
#include <array>
#include <linux/input-event-codes.h>
#include <nlohmann/json.hpp>

namespace prism::wm {

namespace {

enum class OverviewIpcAction { Query, Enter, Exit, Toggle, Invalid };

OverviewIpcAction ParseOverviewIpcAction(std::string_view arg) noexcept
{
    static constexpr std::array<std::pair<std::string_view, OverviewIpcAction>, 7> kActions = {{
        {"on", OverviewIpcAction::Enter},
        {"enter", OverviewIpcAction::Enter},
        {"1", OverviewIpcAction::Enter},
        {"off", OverviewIpcAction::Exit},
        {"exit", OverviewIpcAction::Exit},
        {"0", OverviewIpcAction::Exit},
        {"toggle", OverviewIpcAction::Toggle},
    }};
    for (const auto &[token, action] : kActions) {
        if (arg == token) {
            return action;
        }
    }
    return OverviewIpcAction::Invalid;
}

std::string OverviewErrorReply(std::string_view message)
{
    ipc::CommandReply reply;
    reply.status = "error";
    reply.message = std::string(message);
    return nlohmann::json(reply).dump();
}

contracts::MotionTransition ResolveOverviewMotion(const contracts::ThemeSnapshot *theme,
                                                  bool animate)
{
    contracts::MotionTransition instant{};
    instant.name = "overview.zoom";
    instant.duration_ms = 0.0;
    if (!animate || !theme || contracts::IsReducedMotion(theme->motion)) {
        return instant;
    }
    if (const auto *spec = contracts::FindMotion(theme->motion, "group.geometry")) {
        return *spec;
    }
    return instant;
}

contracts::ThemeDecoration ScaleDecoration(contracts::ThemeDecoration style, double scale)
{
    if (!style.enabled) {
        return style;
    }
    style.radius = std::max(4.0, std::round(style.radius * scale));
    style.shadow_blur = std::max(2.0, std::round(style.shadow_blur * scale));
    style.shadow_y = std::round(style.shadow_y * scale);
    return style;
}

} // namespace

contracts::LogicalRect WlrServer::ComputeOverviewStageBounds() const
{
    const auto output = PrimaryLogicalBounds();
    const int width = std::max(1, static_cast<int>(output.width));
    const int height = std::max(1, static_cast<int>(output.height));
    const auto work = WorkArea(width, height);

    const double work_w = std::max(1.0, static_cast<double>(work.width));
    const double work_h = std::max(1.0, static_cast<double>(work.height));
    const double top_reserve = work_h >= 760.0 ? 64.0 : 50.0;
    const double bottom_reserve = work_h >= 760.0 ? 228.0 : 212.0;
    const double avail_w = std::max(1.0, static_cast<double>(output.width) - 140.0);
    const double avail_h = std::max(120.0, work_h - top_reserve - bottom_reserve);
    const double fit_scale = std::min(avail_w / work_w, avail_h / work_h);
    const double max_scale = work_h >= 760.0 ? 0.56 : 0.53;
    const double scale = std::clamp(std::min(max_scale, fit_scale), 0.34, 0.58);

    const double stage_w = std::max(120.0, std::round(work_w * scale));
    const double stage_h = std::max(80.0, std::round(work_h * scale));
    const double stage_x = std::round(static_cast<double>(output.x) +
                                      (static_cast<double>(output.width) - stage_w) / 2.0);
    const double stage_y = std::round(static_cast<double>(output.y) + static_cast<double>(work.y) +
                                      top_reserve + std::max(0.0, (avail_h - stage_h) / 2.0));
    return {stage_x, stage_y, stage_w, stage_h};
}

void WlrServer::SetOverview(bool active)
{
    if (!compositor_) {
        return;
    }
    if (active == overview_active_ && (!active || !overview_exiting_)) {
        return;
    }

    if (active) {
        CloseXdgPopups();
        DismissLayoutPopover();
        if (window_decorations_) {
            window_decorations_->CancelDrag();
        }
        ClearWorkspaceTransitions();
        group_geometry_.reset();
        ClearSurfaceGeometries();
        if (const auto ws = compositor_->GetTreeEngine().GetActiveWorkspace()) {
            ClearGroupFullscreen(ws->GetNodeId());
        }

        overview_exiting_ = false;
        ArrangeXdgViews();
        overview_active_ = true;
        overview_stage_bounds_ = ComputeOverviewStageBounds();

        RefreshOverviewGeometries(true);
        InvalidateLayoutSnapshot();
        PublishLayoutSnapshot();
        InvalidateEffects();
        ScheduleFrames(FrameReason::Layout);
        return;
    }

    overview_active_ = false;
    overview_stage_bounds_ = {};

    const auto spec = ResolveOverviewMotion(theme_snapshot_.get(), true);
    if (!overview_geometries_.empty() && !contracts::IsInstantTransition(spec)) {
        overview_exiting_ = true;
        for (auto &geom : overview_geometries_) {
            if (!geom || !geom->View()) {
                continue;
            }
            auto *view = geom->View();
            const contracts::LogicalRect native{double(view->x), double(view->y),
                                                double(view->width), double(view->height)};
            const auto target_style =
                ResolveDecoration(theme_snapshot_.get(), view == focused_xdg_view_, false, false)
                    .style;
            geom->SetFreeTarget(false);
            geom->Start(geom->Submitted(), native, geom->Decoration(), target_style, spec);
        }
    } else {
        overview_exiting_ = false;
        ClearOverviewGeometries();
    }

    InvalidateLayoutSnapshot();
    PublishLayoutSnapshot();
    UpdateXdgPointerFocus(static_cast<uint32_t>(core::CurrentTimeNs() / 1000000));
    InvalidateEffects();
    ScheduleFrames(FrameReason::Layout);
}

void WlrServer::ToggleOverview()
{
    SetOverview(!overview_active_);
}

void WlrServer::RefreshOverviewGeometries(bool animate_from_native, int slide_direction)
{
    if (!overview_active_ || !compositor_) {
        return;
    }

    overview_stage_bounds_ = ComputeOverviewStageBounds();
    const auto output = PrimaryLogicalBounds();
    const int width = std::max(1, static_cast<int>(output.width));
    const int height = std::max(1, static_cast<int>(output.height));
    auto usable = WorkArea(width, height);
    usable.x += output.x;
    usable.y += output.y;

    const double usable_w = std::max(1.0, static_cast<double>(usable.width));
    const double usable_h = std::max(1.0, static_cast<double>(usable.height));
    const double sx = overview_stage_bounds_.width / usable_w;
    const double sy = overview_stage_bounds_.height / usable_h;
    const auto spec = ResolveOverviewMotion(theme_snapshot_.get(), animate_from_native);
    const contracts::MotionTransition *slide_spec =
        (slide_direction != 0 && theme_snapshot_ &&
         !contracts::IsReducedMotion(theme_snapshot_->motion))
            ? contracts::FindMotion(theme_snapshot_->motion, "workspace.switch")
            : nullptr;
    const contracts::MotionChoreography *slide_choreo =
        (slide_spec && !contracts::IsInstantTransition(*slide_spec))
            ? contracts::FindChoreography(theme_snapshot_->motion, "workspace.slide")
            : nullptr;

    std::vector<std::unique_ptr<SurfaceGeometry>> previous = std::move(overview_geometries_);
    overview_geometries_.clear();
    bool changed = false;

    for (auto &view : xdg_views_) {
        if (!view || view->dialog || !view->mapped || !view->visible || !view->managed) {
            continue;
        }

        const contracts::LogicalRect native{double(view->x), double(view->y), double(view->width),
                                            double(view->height)};
        const contracts::LogicalRect dst{
            overview_stage_bounds_.x + (native.x - static_cast<double>(usable.x)) * sx,
            overview_stage_bounds_.y + (native.y - static_cast<double>(usable.y)) * sy,
            std::max(16.0, native.width * sx), std::max(16.0, native.height * sy)};

        std::unique_ptr<SurfaceGeometry> geom;
        for (auto it = previous.begin(); it != previous.end(); ++it) {
            if (*it && (*it)->View() == view.get()) {
                geom = std::move(*it);
                previous.erase(it);
                break;
            }
        }

        const auto native_style =
            ResolveDecoration(theme_snapshot_.get(), view.get() == focused_xdg_view_, false, false)
                .style;
        const auto scaled_style = ScaleDecoration(native_style, std::min(sx, sy));

        contracts::LogicalRect from_rect = animate_from_native ? native : dst;
        contracts::ThemeDecoration from_style = animate_from_native ? native_style : scaled_style;
        contracts::MotionTransition active_spec = spec;
        if (geom) {
            const auto current_target = geom->Target();
            const bool same_target = std::abs(current_target.x - dst.x) < 0.5 &&
                                     std::abs(current_target.y - dst.y) < 0.5 &&
                                     std::abs(current_target.width - dst.width) < 0.5 &&
                                     std::abs(current_target.height - dst.height) < 0.5;
            if (same_target) {
                overview_geometries_.push_back(std::move(geom));
                continue;
            }
            from_rect = geom->Submitted();
            from_style = geom->Decoration();
        } else {
            geom = std::make_unique<SurfaceGeometry>(view.get());
            if (!animate_from_native && slide_choreo && slide_spec) {
                const double dx = static_cast<double>(slide_direction) *
                                  std::abs(slide_choreo->enter_pose.translate_x) * sx;
                const double sc = std::clamp(slide_choreo->enter_pose.scale, 0.85, 1.0);
                const double sw = std::max(16.0, dst.width * sc);
                const double sh = std::max(16.0, dst.height * sc);
                from_rect = {dst.x + dx + (dst.width - sw) * 0.5, dst.y + (dst.height - sh) * 0.5,
                             sw, sh};
                active_spec = *slide_spec;
            }
        }

        geom->SetFreeTarget(true);
        geom->Start(from_rect, dst, from_style, scaled_style, active_spec);
        overview_geometries_.push_back(std::move(geom));
        changed = true;
    }

    // Remaining previous geometries (from other workspaces) destruct and restore cleanly.
    if (!previous.empty()) {
        changed = true;
        previous.clear();
    }
    if (changed) {
        InvalidateEffects();
        ScheduleFrames(FrameReason::Layout);
    }
}

bool WlrServer::PrepareOverviewGeometries()
{
    if (overview_geometries_.empty()) {
        return false;
    }

    bool touched = false;
    for (auto it = overview_geometries_.begin(); it != overview_geometries_.end();) {
        auto &geom = *it;
        if (!geom || !geom->ValidTarget()) {
            it = overview_geometries_.erase(it);
            touched = true;
            continue;
        }
        if (!geom->NeedsFrame()) {
            ++it;
            continue;
        }
        touched = true;
        if (!geom->Prepare()) {
            it = overview_geometries_.erase(it);
        } else {
            ++it;
        }
    }
    return touched;
}

void WlrServer::FinishOverviewGeometries(bool submitted)
{
    if (overview_geometries_.empty()) {
        overview_exiting_ = false;
        return;
    }

    bool all_settled = true;
    for (auto &geom : overview_geometries_) {
        if (!geom) {
            continue;
        }
        const bool settled = geom->SubmittedFrame(submitted);
        if (!settled || geom->NeedsFrame()) {
            all_settled = false;
        }
    }

    if (overview_exiting_ && all_settled) {
        ClearOverviewGeometries();
        overview_exiting_ = false;
        InvalidateEffects();
        UpdateXdgPointerFocus(static_cast<uint32_t>(core::CurrentTimeNs() / 1000000));
    }
}

bool WlrServer::OverviewNeedsFrame() const noexcept
{
    for (const auto &geom : overview_geometries_) {
        if (geom && geom->NeedsFrame()) {
            return true;
        }
    }
    return false;
}

void WlrServer::RestoreOverviewGeometries() noexcept
{
    for (auto &geom : overview_geometries_) {
        if (geom) {
            geom->Restore();
        }
    }
}

void WlrServer::RestoreOverviewGeometryForSurface(wlr_surface *surface) noexcept
{
    if (!surface || overview_geometries_.empty()) {
        return;
    }
    if (auto *geom = FindOverviewGeometryForSurface(surface)) {
        geom->Restore();
    }
}

void WlrServer::EraseOverviewGeometry(const WlrXdgView *view) noexcept
{
    if (!view || overview_geometries_.empty()) {
        return;
    }
    std::erase_if(overview_geometries_,
                  [view](const auto &geom) { return !geom || geom->View() == view; });
}

void WlrServer::ClearOverviewGeometries() noexcept
{
    overview_geometries_.clear();
}

SurfaceGeometry *WlrServer::FindOverviewGeometry(const WlrXdgView *view) const noexcept
{
    if (!view) {
        return nullptr;
    }
    for (const auto &geom : overview_geometries_) {
        if (geom && geom->View() == view) {
            return geom.get();
        }
    }
    return nullptr;
}

SurfaceGeometry *WlrServer::FindOverviewGeometryForSurface(wlr_surface *surface) const noexcept
{
    if (!surface || overview_geometries_.empty()) {
        return nullptr;
    }
    auto *root = wlr_surface_get_root_surface(surface);
    for (const auto &geom : overview_geometries_) {
        if (geom && geom->View() && geom->View()->toplevel &&
            geom->View()->toplevel->base->surface == root) {
            return geom.get();
        }
    }
    return nullptr;
}

SurfaceGeometry *WlrServer::FindOverviewGeometryForNode(const wlr_scene_node *node) const noexcept
{
    if (!node || overview_geometries_.empty()) {
        return nullptr;
    }
    for (const auto &geom : overview_geometries_) {
        if (geom && geom->View() && geom->View()->scene_tree &&
            &geom->View()->scene_tree->node == node) {
            return geom.get();
        }
    }
    return nullptr;
}

bool WlrServer::HandleOverviewPointerButton(double lx, double ly, uint32_t button, uint32_t state)
{
    if (!overview_active_ || state != WLR_BUTTON_PRESSED || (button != BTN_LEFT && button != 1U)) {
        return false;
    }

    for (const auto &view : xdg_views_) {
        if (view && view->dialog && view->modal && view->mapped && view->visible &&
            !view->dialog_orphaned) {
            return false;
        }
    }

    double sx = 0.0;
    double sy = 0.0;
    for (auto *tree : {overlay_tree_, chrome_tree_}) {
        if (tree && wlr_scene_node_at(&tree->node, lx, ly, &sx, &sy) != nullptr) {
            return false;
        }
    }

    for (auto it = overview_geometries_.rbegin(); it != overview_geometries_.rend(); ++it) {
        if (!*it) {
            continue;
        }
        if ((*it)->Hit(lx, ly, sx, sy) != nullptr) {
            WlrXdgView *target = (*it)->View();
            if (target) {
                FocusXdgView(target);
            }
            SetOverview(false);
            return true;
        }
    }
    return false;
}

void WlrServer::HandleWorkspaceCommand(const launch::ControlMessage &message)
{
    const auto principal = LayoutPrincipal(message.permit);
    const bool allowed = contracts::HasWmCapability(principal.wm_capabilities,
                                                    contracts::WmCapabilityFlags::WorkspaceControl);
    if (!principal.mapped || !allowed || !compositor_) {
        return;
    }

    const auto &cmd = message.workspace_command;
    switch (cmd.op) {
    case contracts::WorkspaceCommandOp::ToggleOverview:
        ToggleOverview();
        return;
    case contracts::WorkspaceCommandOp::EnterOverview:
        SetOverview(true);
        return;
    case contracts::WorkspaceCommandOp::ExitOverview:
        SetOverview(false);
        return;
    case contracts::WorkspaceCommandOp::SwitchWorkspace:
        if (compositor_->SwitchWorkspace(cmd.workspace_name)) {
            if (overview_exiting_) {
                overview_exiting_ = false;
                ClearOverviewGeometries();
            }
            ArrangeXdgViews();
            SynchronizeXdgFocus();
        }
        return;
    case contracts::WorkspaceCommandOp::SwitchRelative:
        if (compositor_->SwitchWorkspaceRelative(cmd.delta, false)) {
            if (overview_exiting_) {
                overview_exiting_ = false;
                ClearOverviewGeometries();
            }
            ArrangeXdgViews();
            SynchronizeXdgFocus();
        }
        return;
    case contracts::WorkspaceCommandOp::CreateWorkspace:
        if (!compositor_->CreateNewWorkspace().empty()) {
            if (overview_exiting_) {
                overview_exiting_ = false;
                ClearOverviewGeometries();
            }
            ArrangeXdgViews();
            SynchronizeXdgFocus();
        }
        return;
    case contracts::WorkspaceCommandOp::RemoveWorkspace:
        if (compositor_->RemoveWorkspace(cmd.workspace_name)) {
            if (overview_exiting_) {
                overview_exiting_ = false;
                ClearOverviewGeometries();
            }
            ArrangeXdgViews();
            SynchronizeXdgFocus();
        }
        return;
    case contracts::WorkspaceCommandOp::FocusNode: {
        const Window *win = compositor_->GetTreeEngine().FindWindowByNodeId(cmd.node_id);
        if (!win && compositor_->GetTreeEngine().FindMinimizedWindow(cmd.node_id)) {
            (void)RestoreMinimizedNode(cmd.node_id, 0U);
            return;
        }
        if (win) {
            for (const auto &view : xdg_views_) {
                if (view && view->managed.get() == win && view->mapped) {
                    FocusXdgView(view.get());
                    break;
                }
            }
        }
        if (overview_active_) {
            SetOverview(false);
        }
        return;
    }
    case contracts::WorkspaceCommandOp::ApplyPreset:
        // Orchestrated by prism-launcher via ControlType::ApplyPresetTopology.
        return;
    case contracts::WorkspaceCommandOp::SetWorkspacePresetId:
        if (compositor_->GetTreeEngine().SetWorkspacePresetId(cmd.workspace_name, cmd.preset_id)) {
            InvalidateLayoutSnapshot();
            PublishLayoutSnapshot();
        }
        return;
    case contracts::WorkspaceCommandOp::MinimizeNode:
    case contracts::WorkspaceCommandOp::RestoreNode:
    case contracts::WorkspaceCommandOp::ToggleFullscreenNode:
    case contracts::WorkspaceCommandOp::CloseNode:
    case contracts::WorkspaceCommandOp::ApplyTemplateSlot:
    case contracts::WorkspaceCommandOp::FlipAxis:
    case contracts::WorkspaceCommandOp::EqualizeWorkspace:
    case contracts::WorkspaceCommandOp::DismissPlaceholder:
    case contracts::WorkspaceCommandOp::DismissLayoutPopover:
    case contracts::WorkspaceCommandOp::SetWindowAnchor:
    case contracts::WorkspaceCommandOp::LaunchIntoSlot:
        HandleWindowWorkspaceCommand(cmd);
        return;
    }
}

std::string WlrServer::IpcWorkspaceCreate(const std::string &, const std::vector<std::string> &)
{
    if (!compositor_) {
        return OverviewErrorReply("No compositor");
    }
    const std::string created = compositor_->CreateNewWorkspace();
    if (created.empty()) {
        return OverviewErrorReply("Failed to create workspace");
    }
    ArrangeXdgViews();
    SynchronizeXdgFocus();
    ipc::CommandReply reply;
    reply.status = "ok";
    reply.workspace = created;
    reply.active_workspace = created;
    reply.overview_active = overview_active_;
    return nlohmann::json(reply).dump();
}

std::string WlrServer::IpcWorkspaceRemove(const std::string &, const std::vector<std::string> &args)
{
    if (!compositor_ || args.empty()) {
        return OverviewErrorReply("Usage: workspace_remove <name>");
    }
    if (!compositor_->RemoveWorkspace(args[0])) {
        return OverviewErrorReply("Cannot remove workspace '" + args[0] + "'");
    }
    ArrangeXdgViews();
    SynchronizeXdgFocus();
    ipc::CommandReply reply;
    reply.status = "ok";
    reply.workspace = args[0];
    if (const auto active = compositor_->GetTreeEngine().GetActiveWorkspace()) {
        reply.active_workspace = active->GetName();
    }
    reply.overview_active = overview_active_;
    return nlohmann::json(reply).dump();
}

std::string WlrServer::IpcOverview(const std::string &, const std::vector<std::string> &args)
{
    if (!compositor_) {
        return OverviewErrorReply("No compositor");
    }
    const OverviewIpcAction action =
        args.empty() ? OverviewIpcAction::Query : ParseOverviewIpcAction(args[0]);
    switch (action) {
    case OverviewIpcAction::Query:
        break;
    case OverviewIpcAction::Enter:
        SetOverview(true);
        break;
    case OverviewIpcAction::Exit:
        SetOverview(false);
        break;
    case OverviewIpcAction::Toggle:
        ToggleOverview();
        break;
    case OverviewIpcAction::Invalid:
        return OverviewErrorReply("Usage: overview [on|off|toggle]");
    }
    ipc::CommandReply reply;
    reply.status = "ok";
    reply.overview_active = overview_active_;
    if (const auto active = compositor_->GetTreeEngine().GetActiveWorkspace()) {
        reply.active_workspace = active->GetName();
    }
    return nlohmann::json(reply).dump();
}

} // namespace prism::wm
