#include "master_load_session_p.hpp"
#include <stdexcept>

namespace prism::runtime {
ComponentSource MasterLoadSession::Impl::Source(std::size_t index) const
{
    if (index >= 2 && definition && index - 2 < definition->components.size()) {
        const auto &unit = definition->components[index - 2];
        return {unit.id, unit.source_path.generic_string(), {}};
    }
    return {index == 1 ? "layout" : request->frontend.frontend.entry.role,
            index == 1 && definition ? definition->layout_path.generic_string()
                                     : request->frontend.frontend.entry.path,
            {}};
}

MasterLoadSession::Impl::EntryState &MasterLoadSession::Impl::State(std::size_t index)
{
    if (index == 0) {
        return entry;
    }
    if (index == 1) {
        return layout;
    }
    return units.at(index - 2);
}

bool MasterLoadSession::Impl::SubmitEntry(std::size_t index, EntryState &state, std::string path,
                                          FrontendKind kind, TaskPriority priority)
{
    auto input = request->frontend;
    input.id = index * 4 + 1;
    input.priority = priority;
    input.frontend.entry = {Source(index).component_id, std::move(path)};
    input.frontend.kind = kind;
    // A lock describes one selected entry and cannot be reused for other units.
    if (index) {
        input.frontend.expected_lock.reset();
    }
    const auto result = channel->Submit(MakeFrontendTask(std::move(input)));
    if (result == TaskSubmitResult::Accepted) {
        state.phase = Phase::Preparing;
        return true;
    }
    if (result != TaskSubmitResult::Busy) {
        throw std::runtime_error("Cannot schedule frontend preparation");
    }
    return false;
}

void MasterLoadSession::Impl::DispatchEntry(std::size_t index, EntryState &state, std::string path,
                                            FrontendKind kind, TaskPriority priority)
{
    if (state.phase == Phase::Idle) {
        SubmitEntry(index, state, std::move(path), kind, priority);
    } else if (state.phase == Phase::Prepared) {
        const auto result =
            channel->Submit(MakeFrontendPublicationTask(index * 4 + 2, state.output, priority));
        if (result == TaskSubmitResult::Accepted) {
            state.phase = Phase::Publishing;
            state.output.reset();
        } else if (result != TaskSubmitResult::Busy) {
            throw std::runtime_error("Cannot schedule frontend publication");
        }
    } else if (state.phase == Phase::Published && index >= 2 &&
               priority == TaskPriority::Deferred) {
        const auto result = channel->Submit(MakeFrontendRegionTask(
            {index * 4 + 3, composed, definition->components[index - 2].id, state.output}));
        if (result == TaskSubmitResult::Accepted) {
            state.phase = Phase::Validating;
            state.output.reset();
        } else if (result != TaskSubmitResult::Busy) {
            throw std::runtime_error("Cannot schedule frontend region validation");
        }
    }
}
} // namespace prism::runtime
