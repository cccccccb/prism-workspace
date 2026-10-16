#include "module_feedback_p.hpp"

#include <cstddef>
#include <limits>
#include <utility>

namespace prism::sdk {
namespace {
class FeedbackCall {
public:
    explicit FeedbackCall(bool &active) noexcept : active_(active)
    {
        active_ = true;
    }

    ~FeedbackCall()
    {
        active_ = false;
    }

private:
    bool &active_;
};

bool ValidView(PrismFeedbackStringViewV1 view, std::size_t maximum) noexcept
{
    return view.size <= maximum && (view.data || !view.size);
}

std::string Copy(PrismFeedbackStringViewV1 view)
{
    return view.size ? std::string(view.data, view.size) : std::string{};
}

std::optional<contracts::OwnerFeedbackRequest> CopyRequest(const PrismFeedbackRequestV1 *request)
{
    constexpr auto minimum =
        offsetof(PrismFeedbackRequestV1, duration_ms) + sizeof(request->duration_ms);
    if (!request || request->struct_size < minimum ||
        request->actions_size > contracts::kMaxOwnerFeedbackActions ||
        (!request->actions && request->actions_size) ||
        !ValidView(request->title, contracts::kMaxOwnerFeedbackTitleBytes) ||
        !ValidView(request->message, contracts::kMaxOwnerFeedbackMessageBytes)) {
        return std::nullopt;
    }
    for (std::size_t at = 0; at < request->actions_size; ++at) {
        const auto &action = request->actions[at];
        if (action.struct_size < sizeof(PrismFeedbackActionV1) ||
            !ValidView(action.label, contracts::kMaxOwnerFeedbackActionLabelBytes)) {
            return std::nullopt;
        }
    }

    contracts::OwnerFeedbackRequest owned;
    owned.request_id = 1;
    owned.kind = static_cast<contracts::OwnerFeedbackKind>(request->kind);
    owned.title = Copy(request->title);
    owned.message = Copy(request->message);
    owned.duration_ms = request->duration_ms;
    owned.actions.reserve(request->actions_size);
    for (std::size_t at = 0; at < request->actions_size; ++at) {
        const auto &action = request->actions[at];
        owned.actions.push_back({action.id, Copy(action.label)});
    }
    if (!contracts::ValidateOwnerFeedbackRequest(owned)) {
        return std::nullopt;
    }
    return owned;
}
} // namespace

bool ModuleSession::SupportsFeedback() const noexcept
{
    return OnOwnerThread() && !closed_ && feedback_->submit && feedback_->dismiss &&
           feedback_->capabilities;
}

std::uint32_t ModuleSession::FeedbackCapabilities(void *context) noexcept
{
    if (!context || !static_cast<ModuleSession *>(context)->OnOwnerThread()) {
        return 0;
    }
    auto &self = *static_cast<ModuleSession *>(context);
    auto &state = *self.feedback_;
    if (!self.SupportsFeedback() || state.querying) {
        return 0;
    }

    try {
        const FeedbackCall querying(state.querying);
        const auto capabilities = state.capabilities();
        return self.closed_ ? 0 : capabilities & contracts::kOwnerFeedbackCapability;
    } catch (...) {
        return 0;
    }
}

PrismFeedbackAdmissionV1 ModuleSession::ShowFeedback(void *context,
                                                     const PrismFeedbackRequestV1 *request) noexcept
{
    const PrismFeedbackAdmissionV1 rejected{0, PRISM_FEEDBACK_REJECTED_V1};
    if (!context || !static_cast<ModuleSession *>(context)->OnOwnerThread()) {
        return rejected;
    }
    auto &self = *static_cast<ModuleSession *>(context);
    auto &state = *self.feedback_;
    if (self.closed_ || !self.started_ || !self.instance_ || state.submitting || state.querying ||
        !self.module_.Api().on_feedback_result ||
        state.last_request == std::numeric_limits<std::uint64_t>::max()) {
        return rejected;
    }
    if (state.pending) {
        return {0, PRISM_FEEDBACK_BUSY_V1};
    }

    try {
        const FeedbackCall submitting(state.submitting);
        auto owned = CopyRequest(request);
        if (!owned || (!owned->actions.empty() && !self.module_.Api().on_feedback_action) ||
            !(FeedbackCapabilities(context) & contracts::kOwnerFeedbackCapability)) {
            return rejected;
        }
        owned->request_id = ++state.last_request;
        const auto id = owned->request_id;
        state.pending = *owned;
        const auto admission = state.submit(*owned);
        if (self.closed_ || admission != contracts::FeedbackAdmission::Accepted) {
            state.pending.reset();
            return {0, admission == contracts::FeedbackAdmission::Busy
                           ? PRISM_FEEDBACK_BUSY_V1
                           : PRISM_FEEDBACK_REJECTED_V1};
        }
        return {id, PRISM_FEEDBACK_ACCEPTED_V1};
    } catch (...) {
        state.pending.reset();
        return rejected;
    }
}

bool ModuleSession::DeliverFeedbackResult(const contracts::OwnerFeedbackResult &result)
{
    auto &state = *feedback_;
    if (!OnOwnerThread() || closed_ || !instance_ || state.submitting || state.querying ||
        !state.pending || state.pending->request_id != result.request_id ||
        !module_.Api().on_feedback_result || !result.ui_owner || !result.ui_generation ||
        static_cast<unsigned>(result.status) >
            static_cast<unsigned>(contracts::FeedbackResultStatus::Superseded)) {
        return false;
    }
    if (result.status == contracts::FeedbackResultStatus::Committed) {
        state.visible = std::move(state.pending);
    }
    state.pending.reset();
    const PrismFeedbackResultV1 projected{sizeof(projected), result.request_id, result.ui_owner,
                                          result.ui_generation,
                                          static_cast<std::uint32_t>(result.status)};
    try {
        module_.Api().on_feedback_result(instance_, &projected);
        return true;
    } catch (...) {
        return false;
    }
}

std::int32_t ModuleSession::DismissFeedback(void *context, std::uint64_t id) noexcept
{
    if (!context || !static_cast<ModuleSession *>(context)->OnOwnerThread()) {
        return PRISM_FEEDBACK_WRONG_THREAD_V1;
    }
    auto &self = *static_cast<ModuleSession *>(context);
    auto &state = *self.feedback_;
    if (self.closed_) {
        return PRISM_FEEDBACK_CLOSED_V1;
    }
    if (!self.instance_ || state.submitting || state.querying || !state.dismiss || !id ||
        ((!state.pending || state.pending->request_id != id) &&
         (!state.visible || state.visible->request_id != id))) {
        return PRISM_FEEDBACK_INVALID_V1;
    }

    try {
        const FeedbackCall submitting(state.submitting);
        if (!state.dismiss(id) || self.closed_) {
            return self.closed_ ? PRISM_FEEDBACK_CLOSED_V1 : PRISM_FEEDBACK_INVALID_V1;
        }
        // Pending cancellation keeps its slot until the terminal result arrives.
        if (state.visible && state.visible->request_id == id) {
            state.visible.reset();
        }
        return PRISM_FEEDBACK_DISMISSED_V1;
    } catch (...) {
        return PRISM_FEEDBACK_INVALID_V1;
    }
}

bool ModuleSession::DeliverFeedbackAction(const contracts::OwnerFeedbackAction &action)
{
    if (!OnOwnerThread() || closed_ || !instance_ || !module_.Api().on_feedback_action ||
        feedback_->submitting || feedback_->querying || !feedback_->visible ||
        !contracts::ValidateOwnerFeedbackAction(action, *feedback_->visible)) {
        return false;
    }

    const auto owned = action;
    feedback_->visible.reset();
    const PrismFeedbackActionEventV1 projected{sizeof(projected), owned.request_id,
                                               owned.action_id};
    try {
        module_.Api().on_feedback_action(instance_, &projected);
        return true;
    } catch (...) {
        return false;
    }
}
} // namespace prism::sdk
