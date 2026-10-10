#pragma once
#include "prism/runtime/master_load_session.hpp"
#include <deque>

namespace prism::runtime {
constexpr std::uint64_t kMasterComposeId = (kMaxLoadComponents + 2) * 4 + 1;

struct MasterLoadSession::Impl {
    enum class Phase { Idle, Preparing, Prepared, Publishing, Published, Validating, Complete };

    struct EntryState {
        Phase phase{Phase::Idle};
        std::shared_ptr<const FrontendTaskOutput> output;
        bool success{};
    };

    std::shared_ptr<TaskScheduler> scheduler;
    std::shared_ptr<TaskChannel> channel;
    std::optional<MasterLoadRequest> request;
    EntryState entry, layout;
    std::vector<EntryState> units;
    const LoadDefinition *definition{};
    std::shared_ptr<const FrontendCompositionOutput> composed;
    std::shared_ptr<const LoadPlan> plan;
    std::optional<MasterLoadCompletion> completion;
    std::vector<LoadDiagnostic> deferred_diagnostics;
    std::deque<MasterRegionCompletion> region_completions;
    MasterLoadStats stats;
    LoadTimings timings;
    bool stopped{}, failed{}, composing{}, delivered{};

    void Drain();
    void Dispatch();
    void Complete(TaskCompletion);
    void Fail(LoadDiagnostic);
    void UnitFailed(std::size_t, LoadDiagnostic);
    bool DependenciesReady(const LoadUnit &) const;
    void CancelTasks();
    bool SubmitEntry(std::size_t, EntryState &, std::string, FrontendKind, TaskPriority);
    void DispatchEntry(std::size_t, EntryState &, std::string, FrontendKind, TaskPriority);
    EntryState &State(std::size_t);
    ComponentSource Source(std::size_t) const;
};
} // namespace prism::runtime
