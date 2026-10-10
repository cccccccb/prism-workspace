#include "frontend_compilation_p.hpp"
#include "prism_frontend_identity.hpp"
#include <map>
#include <tuple>
#include <utility>

namespace prism::runtime {
ContentDigest FrontendImplementationDigest()
{
    static const auto digest = ParseDigestHex(PRISM_DSL_IMPLEMENTATION_DIGEST);
    return digest;
}

class FrontendCompiler {
public:
    FrontendCompiler(ModuleIndexLease index, const FrontendRequest &request, std::stop_token stop,
                     FrontendCompilationLimits limits)
        : index_(std::move(index)), request_(request), stop_(stop), limits_(limits)
    {
        if (!limits.snapshot_bytes || limits.snapshot_bytes > 32 * 1024 * 1024) {
            throw ModuleError(ModuleErrorCode::Budget, "Invalid frontend snapshot budget");
        }
    }

    FrontendCandidate Compile()
    {
        CheckSourceCancellation(stop_);
        const auto graph = ResolveModules(
            index_, request_.application, std::span(&request_.entry, 1),
            {FrontendImplementationDigest(), request_.capabilities}, stop_, limits_.graph);
        if (request_.expected_lock) {
            VerifyModuleLock(*request_.expected_lock, *graph);
        }

        const auto typed = BindModule(graph, stop_, limits_.binding);
        const auto &entry = *typed->Declaration(typed->Entries().front().declaration);
        const auto *unit = graph->Source(entry.identity.source);
        const ComponentSource source{entry.name, unit->source->uri, {}};
        auto data = std::make_shared<FrontendCandidate::Data>(
            FrontendCandidate::Data{request_.kind,
                                    Lower(typed, entry, unit->document.origin),
                                    source,
                                    typed->ContentLock(),
                                    {},
                                    {},
                                    0});
        data->digest = DigestContent(EncodeModuleLock(data->lock));

        // Capture only the actually resolved closure. Graph, AST and typed IR are local.
        for (const auto &item : graph->Sources()) {
            Capture(*data, item.source, item.document.origin.id);
            data->dsl_source_bytes += item.source->bytes.size();
        }
        for (const auto &[id, module] : graph->Modules()) {
            if (module.definition.manifest_source) {
                Capture(*data, module.definition.manifest_source, {});
            }
        }
        for (const auto &resource : graph->DataResources()) {
            Capture(*data, resource->bytes, {});
        }

        const FrontendCandidate candidate(std::move(data));
        candidate.VerifySources(index_, stop_);
        return candidate;
    }

private:
    ModuleIndexLease index_;
    const FrontendRequest &request_;
    std::stop_token stop_;
    FrontendCompilationLimits limits_;
    std::map<std::pair<std::uint64_t, std::string>, SourceLease> sources_;

    FrontendPayload Lower(TypedModuleLease typed, const TypedDeclaration &entry,
                          const SourceOrigin &origin) const
    {
        CheckSourceCancellation(stop_);
        switch (request_.kind) {
        case FrontendKind::View:
            if (entry.root) {
                return PrepareExpandedComponent(
                    ExpandComponent(std::move(typed), entry.identity, stop_, limits_.expansion),
                    stop_, limits_.preparation);
            }
            break;
        case FrontendKind::Loading:
            if (entry.loading) {
                return *entry.loading;
            }
            break;
        case FrontendKind::Layout:
            if (entry.root) {
                return PrepareExpandedLayout(
                    ExpandComponent(std::move(typed), entry.identity, stop_, limits_.expansion),
                    stop_, limits_.preparation);
            }
            break;
        case FrontendKind::Theme:
            if (entry.theme) {
                return *entry.theme;
            }
            break;
        case FrontendKind::Motion:
            if (entry.motion) {
                return *entry.motion;
            }
            break;
        }
        throw ModuleError(ModuleErrorCode::InvalidEntry,
                          "Frontend entry does not match the requested result kind", origin,
                          entry.span);
    }

    void Capture(FrontendCandidate::Data &data, SourceLease source, SourceId id)
    {
        CheckSourceCancellation(stop_);
        const auto [found, inserted] =
            sources_.emplace(std::pair{source->provider_instance, source->path}, source);
        if (!inserted) {
            const auto &previous = *found->second;
            if (previous.digest != source->digest || previous.metadata != source->metadata ||
                previous.bytes.size() != source->bytes.size()) {
                throw ModuleError(ModuleErrorCode::SourceChanged,
                                  "Frontend read inconsistent snapshots of the same path",
                                  {id, source->uri});
            }
            return;
        }
        if (source->bytes.size() > limits_.snapshot_bytes - data.source_bytes) {
            throw ModuleError(ModuleErrorCode::Budget, "Frontend source snapshot budget exceeded",
                              {id, source->uri});
        }
        data.source_bytes += source->bytes.size();
        data.receipts.push_back({std::move(source), id});
    }
};

FrontendCandidate PrepareFrontend(ModuleIndexLease index, const FrontendRequest &request,
                                  std::stop_token stop, FrontendCompilationLimits limits)
{
    return FrontendCompiler(std::move(index), request, stop, limits).Compile();
}
} // namespace prism::runtime
