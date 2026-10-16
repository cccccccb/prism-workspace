#include "client_application_p.hpp"
#include "prism/contracts/rounded_region.hpp"
#include "prism/runtime/owner_task_panel.hpp"
#include "prism/runtime/region_transaction.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace prism::sdk {
namespace {
template <typename Scene>
runtime::TextLayoutInfo TextLayout(const Scene &scene, std::string_view region)
{
    const auto layout = scene.TextLayoutInRegion(region);
    if (!layout || !std::isfinite(layout->width) || layout->width <= 0 ||
        !std::isfinite(layout->height) || layout->height <= 0 ||
        !std::isfinite(layout->font_size) || layout->font_size <= 0) {
        throw std::invalid_argument("Feedback text has no readable layout");
    }
    return *layout;
}

std::string WrapText(std::string_view text, const runtime::TextLayoutInfo &layout,
                     const runtime::ShapeText &shape)
{
    auto wrapped = runtime::WrapOwnerTaskText(text, layout.width, layout.font_size, shape);
    std::size_t start = 0;
    while (start < wrapped.size()) {
        const auto end = wrapped.find('\n', start);
        const auto line = std::string_view(wrapped).substr(
            start, end == std::string::npos ? wrapped.size() - start : end - start);
        const auto metrics = shape(line, layout.font_size);
        if (!std::isfinite(metrics.width) || !std::isfinite(metrics.height) || metrics.width < 0 ||
            metrics.height < 0 || (!line.empty() && metrics.height == 0) ||
            metrics.width > layout.width + 0.001 || metrics.height > layout.height + 0.001) {
            throw std::invalid_argument("Feedback line exceeds its readable layout");
        }
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }
    return wrapped;
}

bool ContainsBounds(const contracts::LogicalRect &outer, const contracts::LogicalRect &inner)
{
    return std::isfinite(inner.x) && std::isfinite(inner.y) && std::isfinite(inner.width) &&
           std::isfinite(inner.height) && inner.width > 0 && inner.height > 0 &&
           inner.x >= outer.x && inner.y >= outer.y &&
           inner.x + inner.width <= outer.x + outer.width + 0.001 &&
           inner.y + inner.height <= outer.y + outer.height + 0.001;
}

bool SegmentEntersBounds(contracts::LogicalPoint a, contracts::LogicalPoint b,
                         const contracts::LogicalRect &bounds)
{
    double first = 0;
    double last = 1;
    const std::array origins{a.x, a.y};
    const std::array deltas{b.x - a.x, b.y - a.y};
    const std::array low{bounds.x + 0.001, bounds.y + 0.001};
    const std::array high{bounds.x + bounds.width - 0.001, bounds.y + bounds.height - 0.001};
    for (std::size_t axis = 0; axis < origins.size(); ++axis) {
        if (deltas[axis] == 0) {
            if (origins[axis] <= low[axis] || origins[axis] >= high[axis]) {
                return false;
            }
            continue;
        }
        const auto start = (low[axis] - origins[axis]) / deltas[axis];
        const auto end = (high[axis] - origins[axis]) / deltas[axis];
        first = std::max(first, std::min(start, end));
        last = std::min(last, std::max(start, end));
        if (first >= last) {
            return false;
        }
    }
    return first < last;
}

bool ClipContains(const runtime::InputSnapshotNode &clip, const contracts::LogicalRect &bounds)
{
    if (!ContainsBounds(clip.bounds, bounds)) {
        return false;
    }
    const std::array corners{
        contracts::LogicalPoint{bounds.x, bounds.y},
        contracts::LogicalPoint{bounds.x + bounds.width, bounds.y},
        contracts::LogicalPoint{bounds.x, bounds.y + bounds.height},
        contracts::LogicalPoint{bounds.x + bounds.width, bounds.y + bounds.height}};
    for (const auto point : corners) {
        if (clip.contour
                ? !contracts::ContourContains(*clip.contour, point)
                : !contracts::RoundedRegionContains(point, {clip.bounds, clip.radius}, true)) {
            return false;
        }
    }
    if (clip.contour) {
        for (std::size_t i = 0; i < clip.contour->points.size(); ++i) {
            if (SegmentEntersBounds(clip.contour->points[i],
                                    clip.contour->points[(i + 1) % clip.contour->points.size()],
                                    bounds)) {
                return false;
            }
        }
    }
    return true;
}

void ValidateControl(const runtime::InputSnapshot &input, std::string_view action)
{
    bool found = false;
    const contracts::LogicalRect viewport{0, 0, input.viewport.width, input.viewport.height};
    for (const auto &node : input.nodes) {
        if (!node.visible || node.action != action) {
            continue;
        }
        const auto *parent = input.Find(node.parent);
        if (found || node.bounds.width < 32 || node.bounds.height < 32 ||
            !ContainsBounds(viewport, node.bounds) || !parent ||
            !ContainsBounds(parent->bounds, node.bounds)) {
            throw std::invalid_argument("Feedback control does not fit its layout");
        }
        for (; parent; parent = input.Find(parent->parent)) {
            if (parent->clip && !ClipContains(*parent, node.bounds)) {
                throw std::invalid_argument("Feedback control is clipped");
            }
        }
        found = true;
    }
    if (!found) {
        throw std::invalid_argument("Feedback control is unavailable");
    }
}

template <typename Scene>
void ProjectFeedbackText(const Scene &scene, const contracts::OwnerFeedbackRequest &request,
                         runtime::BindingValues &values, const runtime::ShapeText &shape,
                         std::size_t item)
{
    if (item < 2) {
        const auto region =
            item == 0 ? runtime::kOwnerFeedbackTitleRegion : runtime::kOwnerFeedbackMessageRegion;
        const auto key = item == 0 ? "__prism_feedback_title" : "__prism_feedback_message";
        values.insert_or_assign(key, WrapText(item == 0 ? request.title : request.message,
                                              TextLayout(scene, region), shape));
        return;
    }
    const auto index = item - 2;
    const auto label = TextLayout(scene, runtime::kOwnerFeedbackLabelRegions[index]);
    const auto metrics = shape(request.actions[index].label, label.font_size);
    if (!std::isfinite(metrics.width) || !std::isfinite(metrics.height) || metrics.width <= 0 ||
        metrics.height <= 0 || metrics.width > label.width || metrics.height > label.height) {
        throw std::invalid_argument("Feedback action label exceeds its readable layout");
    }
}

void ProjectFeedback(runtime::Scene &scene, const contracts::OwnerFeedbackRequest &request,
                     runtime::BindingValues &values, const runtime::ShapeText &shape,
                     std::uint64_t generation)
{
    scene.ResolveLayout();
    for (std::size_t item = 0; item < request.actions.size() + 2; ++item) {
        ProjectFeedbackText(scene, request, values, shape, item);
    }
    for (const auto &[key, value] : values) {
        scene.SetBinding(key, value);
    }
    scene.ResolveLayout();
    const auto input = scene.CaptureInputSnapshot();
    if (input->viewport.width < 240 || input->viewport.height < 180) {
        throw std::invalid_argument("Feedback requires at least a 240 by 180 viewport");
    }
    ValidateControl(*input, runtime::OwnerFeedbackActionName(generation, request.request_id, 0));
    for (const auto &action : request.actions) {
        ValidateControl(
            *input, runtime::OwnerFeedbackActionName(generation, request.request_id, action.id));
    }
}
} // namespace

bool ClientApplication::ConfigureOwnerFeedbackPanel(const runtime::PreparedComponent &prepared)
{
    auto &app = *impl_;
    if (!prepared || !prepared.Images().empty() || app.closed || app.failed || app.install ||
        app.owner_feedback_retired || app.owner_feedback_panel_template || app.owner_feedback) {
        return false;
    }
    try {
        runtime::Blueprint root;
        runtime::ComposeOwnerFeedbackPanel(std::move(root), runtime::LinkComponent(prepared));
        app.owner_feedback_panel_template = prepared;
        return true;
    } catch (...) {
        return false;
    }
}

bool ClientApplication::SupportsOwnerFeedback() const noexcept
{
    try {
        const auto &app = *impl_;
        const auto size = app.ui_configure_count
                              ? app.ui_metrics.logical_size
                              : contracts::LogicalSize{static_cast<double>(app.config.width),
                                                       static_cast<double>(app.config.height)};
        return !app.closed && !app.failed && !app.owner_feedback_retired && app.opened_once &&
               app.installed_ui.owner && app.owner_feedback_panel_template && app.scene &&
               app.bridge->terminal.Reason() == runtime::TerminalReason::None &&
               runtime::HasOwnerFeedbackPanel(*app.scene) && size.width >= 240 &&
               size.height >= 180;
    } catch (...) {
        return false;
    }
}

contracts::FeedbackAdmission
ClientApplication::SubmitOwnerFeedback(const contracts::OwnerFeedbackRequest &request)
{
    auto &app = *impl_;
    if (!SupportsOwnerFeedback() || !contracts::ValidateOwnerFeedbackRequest(request) ||
        app.owner_feedback_generation == UINT64_MAX) {
        return contracts::FeedbackAdmission::Rejected;
    }
    // One preparation and one reserved completion slot. Backpressure is explicit;
    // an unread terminal result cannot be overwritten by a subsequent admission.
    if (app.pending_feedback || app.owner_feedback_result || app.owner_feedback_action) {
        return contracts::FeedbackAdmission::Busy;
    }
    try {
        app.pending_feedback.emplace(Impl::PendingFeedback{request, app.installed_ui});
        return contracts::FeedbackAdmission::Accepted;
    } catch (...) {
        return contracts::FeedbackAdmission::Rejected;
    }
}

void ClientApplication::Impl::AdvanceOwnerFeedback()
{
    if (!pending_feedback || owner_feedback_result || owner_feedback_action || closed || failed) {
        return;
    }
    const auto request_id = pending_feedback->request.request_id;
    const auto ui = pending_feedback->ui;
    auto status = contracts::FeedbackResultStatus::Failed;
    try {
        if (ui != installed_ui || owner_feedback_retired || !scene) {
            status = contracts::FeedbackResultStatus::Cancelled;
        } else {
            EnsureUiWorkBudget();
            if (std::chrono::steady_clock::now() >= owner_turn_deadline ||
                owner_turn_nodes >= config.install_limits.nodes_per_turn) {
                return;
            }
            if (!pending_feedback->preparation) {
                PrepareOwnerFeedback(*pending_feedback);
            }
            auto &preparation = *pending_feedback->preparation;
            const auto before = preparation.CompletedWork();
            const bool ready = scene->AdvanceRegions(
                preparation, config.install_limits.nodes_per_turn - owner_turn_nodes,
                owner_turn_deadline);
            owner_turn_nodes += preparation.CompletedWork() - before;
            if (!ready || std::chrono::steady_clock::now() >= owner_turn_deadline) {
                return;
            }
            if (!AdvanceFeedbackProjection(*pending_feedback)) {
                return;
            }
            if (CommitOwnerFeedback(*pending_feedback)) {
                status = contracts::FeedbackResultStatus::Committed;
            }
        }
    } catch (...) {
        // Preparation never changes the visible request. Publication failure
        // handling belongs to CommitOwnerFeedback after its commit boundary.
    }
    if (!owner_feedback_result) {
        owner_feedback_result = {request_id, ui.owner, ui.generation, status};
    }
    pending_feedback.reset();
}

std::optional<contracts::OwnerFeedbackResult> ClientApplication::TakeOwnerFeedbackResult()
{
    auto result = impl_->owner_feedback_result;
    impl_->owner_feedback_result.reset();
    return result;
}

void ClientApplication::Impl::PrepareOwnerFeedback(PendingFeedback &pending)
{
    pending.generation = owner_feedback_generation + 1;
    const auto shared = runtime::LinkComponent(*owner_feedback_panel_template);
    const std::array updates{runtime::RegionUpdate{
        std::string(runtime::kOwnerFeedbackPanelRegion),
        runtime::InstantiateOwnerFeedbackPanel(shared, pending.request, pending.generation)}};
    pending.values = binding_values;
    for (const auto &[key, value] : OwnerPanelDefaults()) {
        pending.values.insert_or_assign(key, value);
    }
    for (const auto &[key, value] : owner_task_bindings) {
        pending.values.insert_or_assign(key, value);
    }
    pending.feedback = runtime::OwnerFeedbackPanelBindings(pending.request);
    for (const auto &[key, value] : pending.feedback) {
        pending.values.insert_or_assign(key, value);
    }
    pending.preparation = scene->PrepareRegions(updates, pending.values, true);
}

bool ClientApplication::Impl::AdvanceFeedbackProjection(PendingFeedback &pending)
{
    using Phase = PendingFeedback::ProjectionPhase;
    auto &candidate = *pending.preparation;
    while (owner_turn_nodes < config.install_limits.nodes_per_turn &&
           std::chrono::steady_clock::now() < owner_turn_deadline) {
        switch (pending.projection_phase) {
        case Phase::InitialStart:
            candidate.BeginLayout(*scene, pending.values);
            pending.projection_phase = Phase::InitialLayout;
            break;
        case Phase::InitialLayout:
        case Phase::FinalLayout: {
            const auto before = candidate.CompletedWork();
            const bool ready = candidate.AdvanceLayout(
                *scene, config.install_limits.nodes_per_turn - owner_turn_nodes,
                owner_turn_deadline);
            owner_turn_nodes += candidate.CompletedWork() - before;
            if (!ready) {
                return false;
            }
            pending.projection_phase =
                pending.projection_phase == Phase::InitialLayout ? Phase::Text : Phase::Input;
            continue;
        }
        case Phase::Text:
            if (pending.projection_cursor < pending.request.actions.size() + 2) {
                ProjectFeedbackText(candidate, pending.request, pending.feedback,
                                    std::bind_front(&Impl::ShapeText, this),
                                    pending.projection_cursor++);
            } else {
                pending.projection_cursor = 0;
                pending.projection_phase = Phase::FinalStart;
            }
            break;
        case Phase::FinalStart:
            for (const auto &[key, value] : pending.feedback) {
                pending.values.insert_or_assign(key, value);
            }
            candidate.BeginLayout(*scene, pending.values);
            pending.projection_phase = Phase::FinalLayout;
            break;
        case Phase::Input:
            pending.projection_input = candidate.CaptureInputSnapshot(*scene);
            if (pending.projection_input->viewport.width < 240 ||
                pending.projection_input->viewport.height < 180) {
                throw std::invalid_argument("Feedback requires at least a 240 by 180 viewport");
            }
            pending.projection_phase = Phase::Controls;
            break;
        case Phase::Controls:
            if (pending.projection_cursor <= pending.request.actions.size()) {
                const auto action = pending.projection_cursor == 0
                                        ? 0
                                        : pending.request.actions[pending.projection_cursor - 1].id;
                ValidateControl(*pending.projection_input,
                                runtime::OwnerFeedbackActionName(
                                    pending.generation, pending.request.request_id, action));
                ++pending.projection_cursor;
            } else {
                pending.projection_phase = Phase::ValidationStart;
            }
            break;
        case Phase::ValidationStart:
            pending.feedback.insert_or_assign("__prism_feedback_visible",
                                              !owner_task_scope.has_value());
            for (const auto &[key, value] : pending.feedback) {
                pending.values.insert_or_assign(key, value);
            }
            candidate.BeginValidation(*scene, pending.values);
            pending.projection_phase = Phase::Validation;
            break;
        case Phase::Validation: {
            const auto before = candidate.CompletedWork();
            const bool ready = candidate.AdvanceValidation(
                *scene, config.install_limits.nodes_per_turn - owner_turn_nodes,
                owner_turn_deadline);
            owner_turn_nodes += candidate.CompletedWork() - before;
            if (!ready) {
                return false;
            }
            pending.projection_phase = Phase::Ready;
            continue;
        }
        case Phase::Ready:
            return true;
        }
        ++owner_turn_nodes;
    }
    return false;
}

bool ClientApplication::Impl::CommitOwnerFeedback(PendingFeedback &pending)
{
    auto &app = *this;
    const auto &request = pending.request;
    const auto generation = pending.generation;
    auto &values = pending.values;
    auto &feedback = pending.feedback;
    auto &candidate = *pending.preparation;
    bool committed = false;
    try {
        std::string failure;
        if (!candidate.LayoutReady() ||
            pending.projection_phase != PendingFeedback::ProjectionPhase::Ready) {
            return false;
        }
        const bool hidden = app.owner_task_scope.has_value();
        feedback.insert_or_assign("__prism_feedback_visible", !hidden);
        for (const auto &[key, value] : feedback) {
            values.insert_or_assign(key, value);
        }
        // Copy all owned state before the live transaction. Rejection preserves the old feedback.
        std::optional<contracts::OwnerFeedbackRequest> next(request);
        if (!app.scene->CommitRegions(candidate, values, &failure)) {
            return false;
        }
        committed = true;
        app.owner_feedback.swap(next);
        app.owner_feedback_bindings.swap(feedback);
        app.owner_feedback_generation = generation;
        app.owner_feedback_ui = app.installed_ui;
        app.owner_feedback_hidden = hidden;
        app.owner_feedback_wait_adoption = true;
        const auto duration =
            request.kind == contracts::OwnerFeedbackKind::Error
                ? 0u
                : (request.duration_ms ? request.duration_ms
                                       : contracts::kDefaultOwnerFeedbackDurationMs);
        app.owner_feedback_session.Begin(generation,
                                         static_cast<std::uint64_t>(duration) * 1000000);
        app.InvalidateQueuedFrame();
        app.PublishFramePacket();
        app.QueueRenderUpdate(true);
        if (app.bridge->terminal.Reason() != runtime::TerminalReason::None) {
            app.FailFrontend();
            return false;
        }
        return true;
    } catch (...) {
        if (committed) {
            app.bridge->terminal.Fail(runtime::TerminalReason::InternalFailure);
            app.FailFrontend();
        }
        return false;
    }
}

void ClientApplication::Impl::ClearOwnerFeedback(bool clear_pending)
{
    if (owner_feedback && scene && owner_feedback_ui == installed_ui) {
        scene->SetBinding("__prism_feedback_visible", false);
    }
    owner_feedback.reset();
    owner_feedback_bindings.clear();
    owner_feedback_ui = {};
    owner_feedback_hidden = false;
    owner_feedback_wait_adoption = false;
    owner_feedback_session.Clear();
    if (clear_pending) {
        owner_feedback_action.reset();
    }
}

void ClientApplication::Impl::RetireOwnerFeedback()
{
    owner_feedback_retired = true;
    if (pending_feedback) {
        const auto &pending = *pending_feedback;
        owner_feedback_result = {pending.request.request_id, pending.ui.owner,
                                 pending.ui.generation, contracts::FeedbackResultStatus::Cancelled};
        pending_feedback.reset();
    }
    ClearOwnerFeedback(true);
    owner_feedback_pointers.clear();
}

void ClientApplication::RetireOwnerFeedback()
{
    impl_->RetireOwnerFeedback();
}

bool ClientApplication::DismissOwnerFeedback(std::uint64_t request_id)
{
    auto &app = *impl_;
    if (app.pending_feedback && app.pending_feedback->request.request_id == request_id) {
        const auto &pending = *app.pending_feedback;
        app.owner_feedback_result = {request_id, pending.ui.owner, pending.ui.generation,
                                     contracts::FeedbackResultStatus::Cancelled};
        app.pending_feedback.reset();
        return true;
    }
    if (!app.owner_feedback || app.owner_feedback->request_id != request_id) {
        return false;
    }
    app.ClearOwnerFeedback();
    app.InvalidateQueuedFrame();
    app.PublishFramePacket();
    app.QueueRenderUpdate(true);
    return true;
}

std::optional<contracts::OwnerFeedbackAction> ClientApplication::TakeOwnerFeedbackAction()
{
    auto result = impl_->owner_feedback_action;
    impl_->owner_feedback_action.reset();
    return result;
}

void ClientApplication::Impl::UpdateOwnerFeedbackText()
{
    if (!owner_feedback || owner_feedback_ui != installed_ui || !scene || owner_feedback_hidden) {
        return;
    }
    try {
        ProjectFeedback(*scene, *owner_feedback, owner_feedback_bindings,
                        std::bind_front(&Impl::ShapeText, this), owner_feedback_generation);
    } catch (...) {
        ClearOwnerFeedback();
    }
}
} // namespace prism::sdk
