#pragma once
#include "prism/runtime/frontend_compilation.hpp"
#include "prism/runtime/resource_pack.hpp"
#include "prism/runtime/task_scheduler.hpp"
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace prism::runtime {
// Trusted, already resolved locations. These are not authored import paths or URIs.
struct FrontendDirectorySource {
    SourceProviderId id;
    std::string root;
};

struct FrontendPackSource {
    SourceProviderId id;
    std::string file;
};

using FrontendSourceRegistration = std::variant<FrontendDirectorySource, FrontendPackSource>;

struct FrontendModuleRegistration {
    SourceProviderId provider;
    std::string manifest;
};

struct FrontendProviderContext {
    SourceProviderId provider;
    // Runtime identity of the trusted location and provider kind, not a content/version key.
    ContentDigest location;
};

// One selected entry's context. Do not union Preview and Master registrations.
struct FrontendSourceCatalog {
    std::vector<FrontendSourceRegistration> providers;
    std::vector<FrontendModuleRegistration> modules;
    // Optional trusted package boundary; canonicalized after budget admission.
    std::string package_root;
};

struct FrontendTaskLimits {
    FrontendCompilationLimits compilation;
    ResourcePackLimits pack;
    std::uint64_t sources_bytes{8 * 1024 * 1024};
    std::uint64_t result_bytes{32 * 1024 * 1024};
    // Explicit admission estimate for compiler/JSON/index temporaries, not an RSS cap.
    std::uint64_t workspace_bytes{64 * 1024 * 1024};
};

FrontendTaskLimits SmallFrontendTaskLimits();

struct FrontendTaskRequest {
    std::uint64_t id{};
    TaskPriority priority{TaskPriority::Critical};
    FrontendSourceCatalog sources;
    FrontendRequest frontend;
    CatalogLease catalog{StandardDslCatalog()};
    FrontendTaskLimits limits;
};

struct FrontendTimings {
    std::uint64_t read_us{}, prepare_us{};
};

class FrontendTaskWork;
class FrontendPublicationWork;

class FrontendTaskOutput final : public TaskOutput,
                                 public std::enable_shared_from_this<FrontendTaskOutput> {
public:
    const std::optional<FrontendCandidate> &Candidate() const noexcept;
    const std::optional<LoadDiagnostic> &Diagnostic() const noexcept;
    bool IsPublished() const noexcept;
    FrontendTimings Timings() const noexcept;
    // Prepared copy retains this scheduler output/lease through owner installation.
    PreparedComponent View() const;
    PreparedLayout Layout() const;
    std::span<const FrontendProviderContext> ProviderContexts() const noexcept;
    std::uint64_t SourceContextBytes() const noexcept;
    std::uint64_t RetainedBytes() const noexcept override;

private:
    std::optional<FrontendCandidate> candidate_;
    std::optional<LoadDiagnostic> diagnostic_;
    ModuleIndexLease index_;
    std::vector<FrontendProviderContext> provider_contexts_;
    std::uint64_t result_limit_{};
    std::uint64_t source_context_bytes_{};
    bool published_{};
    FrontendTimings timings_;
    friend class FrontendTaskWork;
    friend class FrontendPublicationWork;
    friend TaskRequest MakeFrontendPublicationTask(std::uint64_t,
                                                   std::shared_ptr<const FrontendTaskOutput>,
                                                   TaskPriority);
};

// No I/O or provider creation here. Small inputs (<=64 KiB, <=16 providers, <=64
// modules) are queued; the scheduler acquires the entire reservation before work.
// No callbacks capturing frontend/platform/business objects, and no parser fallback.
TaskRequest MakeFrontendTask(FrontendTaskRequest request);
// Select a prepared result on the owner, then revalidate on a worker. The new
// output contains frozen values only; original providers are released with input.
TaskRequest MakeFrontendPublicationTask(std::uint64_t id,
                                        std::shared_ptr<const FrontendTaskOutput> prepared,
                                        TaskPriority priority = TaskPriority::Critical);
} // namespace prism::runtime
