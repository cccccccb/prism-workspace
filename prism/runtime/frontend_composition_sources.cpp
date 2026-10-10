#include "frontend_composition_p.hpp"
#include <algorithm>
#include <map>
#include <tuple>

namespace prism::runtime {
namespace {
[[noreturn]] void Fail(const FrontendCandidate &candidate, std::string message)
{
    throw LoadFailure({LoadStage::Semantic, candidate.Source(), 0, std::move(message)});
}

const LockedModule &Application(const FrontendCandidate &candidate)
{
    const auto &lock = candidate.ContentLock();
    if (lock.entries.size() != 1) {
        Fail(candidate, "Composition requires one selected entry per candidate");
    }
    const auto module =
        std::find_if(lock.modules.begin(), lock.modules.end(), [&lock](const auto &value) {
            return value.id == lock.entries.front().module;
        });
    if (module == lock.modules.end() || module->native) {
        Fail(candidate, "Composition candidate has no application identity");
    }
    return *module;
}

void MatchEntry(const FrontendCandidate &loading, const FrontendCandidate &view,
                const std::filesystem::path &declared)
{
    const auto &app = Application(loading);
    const auto &target = Application(view);
    const auto &entry = view.ContentLock().entries.front();
    auto path = declared.generic_string();
    const auto fragment = path.find('#');
    const auto symbol = fragment == path.npos ? std::string{} : path.substr(fragment + 1);
    if (fragment != path.npos) {
        path.resize(fragment);
    }
    const auto expected = NormalizeSourcePath(app.root.empty() ? path : app.root + "/" + path);
    if (app.id != target.id || app.provider != target.provider || app.root != target.root ||
        app.definition != target.definition || entry.path != expected ||
        entry.symbol != (fragment == path.npos ? "Default" : symbol)) {
        Fail(view, "Published entry does not match the declared loading source");
    }
}

class SnapshotSet {
public:
    void Add(const FrontendTaskOutput &output, std::stop_token stop)
    {
        CheckSourceCancellation(stop);
        const auto &candidate = *output.Candidate();
        for (const auto &context : output.ProviderContexts()) {
            const auto [found, inserted] = contexts_.emplace(context.provider, context.location);
            if (!inserted && found->second != context.location) {
                Fail(candidate, "Composition trusted source locations differ");
            }
        }
        const auto &lock = candidate.ContentLock();
        if (first_) {
            if (first_->catalog != lock.catalog || first_->compiler != lock.compiler ||
                first_->capabilities != lock.capabilities) {
                Fail(candidate, "Composition catalog, implementation or capabilities differ");
            }
        } else {
            first_ = &lock;
        }
        for (const auto &source : lock.sources) {
            CheckSourceCancellation(stop);
            Container(candidate, source.provider, source.metadata.container);
            const auto [found, inserted] =
                sources_.emplace(std::pair{source.provider, source.path}, &source);
            if (!inserted &&
                (found->second->content != source.content ||
                 found->second->metadata != source.metadata ||
                 found->second->module != source.module || found->second->uri != source.uri)) {
                Fail(candidate, "Composition shared source snapshot differs: " + source.uri);
            }
        }
        for (const auto &module : lock.modules) {
            const auto [found, inserted] = modules_.emplace(module.id, &module);
            if (!inserted &&
                (found->second->native != module.native ||
                 found->second->provider != module.provider || found->second->root != module.root ||
                 found->second->definition != module.definition ||
                 (module.native && found->second->implementation != module.implementation) ||
                 found->second->resources != module.resources)) {
                Fail(candidate, "Composition shared module snapshot differs: " + module.id.value);
            }
            // Source implementation digests describe the selected closure: Layout and
            // individual Views legitimately cover different files of the same module.
        }
        for (const auto &resource : lock.data) {
            Container(candidate, resource.provider, resource.metadata.container);
            const auto [found, inserted] = resources_.emplace(
                std::tuple{resource.module, resource.provider, resource.path}, &resource);
            if (!inserted && *found->second != resource) {
                Fail(candidate, "Composition shared resource snapshot differs: " + resource.path);
            }
        }
    }

private:
    void Container(const FrontendCandidate &candidate, const SourceProviderId &provider,
                   ContentDigest digest)
    {
        const auto [found, inserted] = containers_.emplace(provider, digest);
        if (!inserted && found->second != digest) {
            Fail(candidate, "Composition source container snapshots differ");
        }
    }

    const ModuleContentLock *first_{};
    std::map<SourceProviderId, ContentDigest> contexts_;
    std::map<SourceProviderId, ContentDigest> containers_;
    std::map<std::pair<SourceProviderId, std::string>, const LockedSource *> sources_;
    std::map<ModuleId, const LockedModule *> modules_;
    std::map<std::tuple<ModuleId, SourceProviderId, std::string>, const LockedResource *>
        resources_;
};
} // namespace

void ValidateFrontendCompositionSources(const FrontendCompositionRequest &request,
                                        std::stop_token stop)
{
    const auto &loading = *request.loading->Candidate();
    const auto &definition = std::get<LoadDefinition>(loading.Payload());
    SnapshotSet snapshots;
    snapshots.Add(*request.loading, stop);
    const auto &layout = *request.layout->Candidate();
    MatchEntry(loading, layout, definition.layout_path);
    snapshots.Add(*request.layout, stop);
    for (const auto &unit : request.critical) {
        CheckSourceCancellation(stop);
        const auto declared =
            std::find_if(definition.components.begin(), definition.components.end(),
                         [&unit](const auto &value) { return value.id == unit.id; });
        if (declared == definition.components.end() || declared->phase != LoadPhase::Critical) {
            Fail(*unit.view->Candidate(), "Composition only accepts declared critical units");
        }
        MatchEntry(loading, *unit.view->Candidate(), declared->source_path);
        snapshots.Add(*unit.view, stop);
    }
}

void ValidateFrontendRegionSources(
    const FrontendTaskOutput &loading,
    std::span<const std::shared_ptr<const FrontendTaskOutput>> previous,
    const FrontendRegionRequest &request, std::stop_token stop)
{
    const auto &definition = std::get<LoadDefinition>(loading.Candidate()->Payload());
    const auto unit =
        std::find_if(definition.components.begin(), definition.components.end(),
                     [&request](const LoadUnit &value) { return value.id == request.component; });
    if (unit == definition.components.end() || unit->phase != LoadPhase::Deferred) {
        Fail(*request.view->Candidate(), "Region is not a declared deferred component");
    }
    MatchEntry(*loading.Candidate(), *request.view->Candidate(), unit->source_path);
    SnapshotSet snapshots;
    snapshots.Add(loading, stop);
    for (const auto &output : previous) {
        snapshots.Add(*output, stop);
    }
    snapshots.Add(*request.view, stop);
}
} // namespace prism::runtime
