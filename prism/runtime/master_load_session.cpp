#include "master_load_session_p.hpp"
#include <algorithm>
#include <stdexcept>

namespace prism::runtime {
MasterLoadSession::MasterLoadSession(std::shared_ptr<TaskScheduler> scheduler)
    : impl_(std::make_unique<Impl>())
{
    impl_->scheduler = scheduler ? std::move(scheduler) : std::make_shared<TaskScheduler>();
    impl_->channel = impl_->scheduler->OpenChannel();
}

MasterLoadSession::~MasterLoadSession()
{
    Stop();
}

LoadSubmitResult MasterLoadSession::Submit(MasterLoadRequest request)
{
    auto &self = *impl_;
    if (self.stopped) {
        return LoadSubmitResult::Closed;
    }
    if (self.request) {
        return LoadSubmitResult::Busy;
    }
    if (!request.load.owner || !request.package_root.is_absolute() ||
        (request.frontend.frontend.kind != FrontendKind::View &&
         request.frontend.frontend.kind != FrontendKind::Loading)) {
        return LoadSubmitResult::Invalid;
    }
    self.request = std::move(request);
    try {
        self.Dispatch();
    } catch (const std::invalid_argument &) {
        self.request.reset();
        return LoadSubmitResult::Invalid;
    }
    return LoadSubmitResult::Accepted;
}

bool MasterLoadSession::Impl::DependenciesReady(const LoadUnit &unit) const
{
    for (const auto &name : unit.after) {
        const auto found =
            std::find_if(definition->components.begin(), definition->components.end(),
                         [&name](const LoadUnit &other) { return other.id == name; });
        if (found == definition->components.end() ||
            !units[found - definition->components.begin()].success) {
            return false;
        }
    }
    return true;
}

void MasterLoadSession::Impl::CancelTasks()
{
    for (std::uint64_t id = 1; id <= kMasterComposeId; ++id) {
        channel->Cancel(id);
    }
}

void MasterLoadSession::Impl::Fail(LoadDiagnostic diagnostic)
{
    if (failed || delivered) {
        return;
    }
    failed = true;
    CancelTasks();
    completion = MasterLoadCompletion{request->load, plan, {}, std::move(diagnostic), timings};
    entry.output.reset();
    layout.output.reset();
    units.clear();
    definition = nullptr;
}

void MasterLoadSession::Impl::UnitFailed(std::size_t index, LoadDiagnostic diagnostic)
{
    if (index >= 2 && definition->components[index - 2].phase == LoadPhase::Deferred) {
        auto &state = units[index - 2];
        state.phase = Phase::Complete;
        state.output.reset();
        deferred_diagnostics.push_back(std::move(diagnostic));
        region_completions.push_back(
            {request->load, definition->components[index - 2].id, {}, deferred_diagnostics.back()});
    } else {
        Fail(std::move(diagnostic));
    }
}

void MasterLoadSession::Impl::Dispatch()
{
    if (!request || failed || stopped) {
        return;
    }
    DispatchEntry(0, entry, request->frontend.frontend.entry.path, request->frontend.frontend.kind,
                  TaskPriority::Critical);
    if (!definition) {
        return;
    }
    DispatchEntry(1, layout, definition->layout_path.generic_string(), FrontendKind::Layout,
                  TaskPriority::Critical);
    bool changed;
    do {
        changed = false;
        for (std::size_t i = 0; i < units.size(); ++i) {
            auto &state = units[i];
            const auto &unit = definition->components[i];
            if (unit.phase == LoadPhase::Deferred && !stats.deferred_started) {
                continue;
            }
            if (state.phase == Phase::Idle) {
                for (const auto &name : unit.after) {
                    const auto dependency =
                        std::find_if(definition->components.begin(), definition->components.end(),
                                     [&name](const LoadUnit &other) { return other.id == name; });
                    const auto &parent = units[dependency - definition->components.begin()];
                    if (parent.phase == Phase::Complete && !parent.success) {
                        UnitFailed(i + 2, {LoadStage::Semantic, Source(i + 2), unit.line,
                                           "Component dependency failed: " + name});
                        changed = true;
                        break;
                    }
                }
            }
            if (state.phase != Phase::Complete && DependenciesReady(unit)) {
                DispatchEntry(i + 2, state, unit.source_path.generic_string(), FrontendKind::View,
                              unit.phase == LoadPhase::Critical ? TaskPriority::Critical
                                                                : TaskPriority::Deferred);
            }
        }
    } while (changed);

    if (!composing && !stats.critical_ready && layout.success) {
        std::vector<FrontendCompositionUnit> critical;
        for (std::size_t i = 0; i < units.size(); ++i) {
            if (definition->components[i].phase == LoadPhase::Critical) {
                if (!units[i].success) {
                    return;
                }
                critical.push_back({definition->components[i].id, units[i].output});
            }
        }
        const auto result = channel->Submit(
            MakeFrontendCompositionTask({kMasterComposeId, entry.output, layout.output,
                                         std::move(critical), request->package_root}));
        composing = result == TaskSubmitResult::Accepted;
        if (!composing && result != TaskSubmitResult::Busy) {
            Fail({LoadStage::Semantic, Source(0), 0, "Cannot schedule critical composition"});
        }
    }
}

void MasterLoadSession::Impl::Complete(TaskCompletion result)
{
    if (!request || stopped || failed) {
        return;
    }
    const bool composition = result.id == kMasterComposeId;
    const auto index = composition ? 0 : (result.id - 1) / 4;
    if (result.error) {
        UnitFailed(index, {result.error->code == TaskErrorCode::Cancelled ? LoadStage::Cancelled
                                                                          : LoadStage::Semantic,
                           Source(index), 0, result.error->message});
        return;
    }
    if (composition) {
        composed = std::dynamic_pointer_cast<const FrontendCompositionOutput>(result.output);
        if (!composed) {
            Fail({LoadStage::Semantic, Source(0), 0, "Invalid composition output"});
        } else if (composed->Diagnostic()) {
            Fail(*composed->Diagnostic());
        } else {
            plan = std::shared_ptr<const LoadPlan>(composed, &composed->Plan());
            stats.critical_ready = true;
            completion = MasterLoadCompletion{request->load, plan, composed->View(), {}, timings};
            layout.output.reset();
            for (std::size_t i = 0; i < units.size(); ++i) {
                if (definition->components[i].phase == LoadPhase::Critical) {
                    units[i].output.reset();
                }
            }
        }
        return;
    }
    auto &state = State(index);
    if ((result.id - 1) % 4 == 2) {
        const auto region = std::dynamic_pointer_cast<const FrontendRegionOutput>(result.output);
        if (!region || region->Diagnostic()) {
            UnitFailed(index, region ? *region->Diagnostic()
                                     : LoadDiagnostic{LoadStage::Semantic, Source(index), 0,
                                                      "Invalid region validation output"});
        } else {
            state.phase = Phase::Complete;
            state.success = true;
            ++stats.deferred_prepared;
            region_completions.push_back(
                {request->load, definition->components[index - 2].id, region->View(), {}});
        }
        return;
    }
    auto output = std::dynamic_pointer_cast<const FrontendTaskOutput>(result.output);
    if (!output || output->Diagnostic() || !output->Candidate()) {
        UnitFailed(index, output && output->Diagnostic()
                              ? *output->Diagnostic()
                              : LoadDiagnostic{LoadStage::Semantic, Source(index), 0,
                                               "Invalid frontend output"});
        return;
    }
    state.output = std::move(output);
    if (!state.output->IsPublished()) {
        state.phase = Phase::Prepared;
        stats.source_bytes += state.output->Candidate()->DslSourceBytes();
        if (stats.source_bytes > kMaxLoadSourceBytes) {
            UnitFailed(index,
                       {LoadStage::Read, Source(index), 0, "Load graph exceeds source budget"});
        }
        return;
    }
    timings.read_us += state.output->Timings().read_us;
    timings.prepare_us += state.output->Timings().prepare_us;
    state.phase = Phase::Published;
    if (index == 0) {
        if (state.output->Candidate()->Kind() == FrontendKind::View) {
            stats.component_count = 1;
            stats.critical_prepared = 1;
            stats.critical_ready = true;
            state.phase = Phase::Complete;
            state.success = true;
            completion = MasterLoadCompletion{request->load, {}, state.output->View(), {}, timings};
        } else {
            definition = &std::get<LoadDefinition>(state.output->Candidate()->Payload());
            stats.component_count = definition->components.size();
            units.resize(stats.component_count);
            state.phase = Phase::Complete;
            state.success = true;
        }
    } else if (index == 1 || definition->components[index - 2].phase == LoadPhase::Critical) {
        state.phase = Phase::Complete;
        state.success = true;
        if (index >= 2) {
            ++stats.critical_prepared;
        }
    }
}

void MasterLoadSession::Impl::Drain()
{
    while (auto result = channel->TakeCompletion()) {
        Complete(std::move(*result));
    }
    Dispatch();
}

std::optional<MasterLoadCompletion> MasterLoadSession::TakeCompletion()
{
    auto &self = *impl_;
    self.Drain();
    auto result = std::move(self.completion);
    self.completion.reset();
    self.delivered |= result.has_value();
    return result;
}

std::optional<MasterRegionCompletion> MasterLoadSession::TakeRegionCompletion()
{
    auto &self = *impl_;
    self.Drain();
    if (self.failed || self.stopped || self.region_completions.empty()) {
        return std::nullopt;
    }
    auto result = std::move(self.region_completions.front());
    self.region_completions.pop_front();
    return result;
}

void MasterLoadSession::MasterPresented(UiLoadId load)
{
    auto &self = *impl_;
    if (!self.request || self.request->load != load || !self.stats.critical_ready || self.failed ||
        self.stopped || self.stats.deferred_started || !self.definition) {
        return;
    }
    self.stats.deferred_started = true;
    self.Dispatch();
}

void MasterLoadSession::Cancel(UiLoadId load)
{
    auto &self = *impl_;
    if (!self.request || self.request->load != load || self.stopped) {
        return;
    }
    if (!self.delivered) {
        self.Fail({LoadStage::Cancelled, self.Source(0), 0, "Frontend loading cancelled"});
    } else {
        self.failed = true;
        self.CancelTasks();
        self.region_completions.clear();
    }
}

void MasterLoadSession::Stop()
{
    auto &self = *impl_;
    if (self.stopped) {
        return;
    }
    self.stopped = true;
    self.channel->Stop();
    self.completion.reset();
    self.region_completions.clear();
    self.units.clear();
    self.definition = nullptr;
    self.layout.output.reset();
    self.entry.output.reset();
    self.plan.reset();
    self.composed.reset();
}

int MasterLoadSession::Fd() const noexcept
{
    return impl_->channel->Fd();
}

MasterLoadStats MasterLoadSession::Stats() const
{
    return impl_->stats;
}

std::span<const LoadDiagnostic> MasterLoadSession::DeferredDiagnostics() const
{
    return impl_->deferred_diagnostics;
}
} // namespace prism::runtime
