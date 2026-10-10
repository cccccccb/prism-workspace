#pragma once
#include "prism/runtime/dsl_component_preparation.hpp"
#include <cstdint>

namespace prism::runtime {
enum class FrontendKind { View, Loading, Theme, Motion, Layout };

struct FrontendRequest {
    ApplicationModule application;
    ModuleEntryRequest entry;
    FrontendKind kind{FrontendKind::View};
    std::vector<std::string> capabilities;
    std::optional<ModuleContentLock> expected_lock;
};

struct FrontendCompilationLimits {
    ModuleGraphLimits graph;
    ModuleBindingLimits binding;
    ComponentExpansionLimits expansion;
    ComponentPreparationLimits preparation;
    std::size_t snapshot_bytes{32 * 1024 * 1024};
};

using FrontendPayload = std::variant<PreparedComponent, LoadDefinition, ThemeDefinition,
                                     MotionDefinition, PreparedLayout>;

// Generated from owned implementation inputs and build settings, not a release version.
ContentDigest FrontendImplementationDigest();

class FrontendCompiler;

class FrontendCandidate {
public:
    FrontendKind Kind() const noexcept;
    const FrontendPayload &Payload() const noexcept;
    const ComponentSource &Source() const noexcept;
    const ModuleContentLock &ContentLock() const noexcept;
    ContentDigest Digest() const noexcept;
    // Unique source/manifest/data snapshot bytes, excluding providers and compiled values.
    std::size_t SourceBytes() const noexcept;
    std::size_t DslSourceBytes() const noexcept;
    // Owned snapshots, lock and typed payload; shared SDK catalog is external.
    std::uint64_t RetainedBytes() const noexcept;
    // Worker-side prepublication check. Requires the original frozen provider instances.
    void VerifySources(const ModuleIndexLease &, std::stop_token stop = {}) const;

private:
    struct Data;
    explicit FrontendCandidate(std::shared_ptr<const Data>);
    std::shared_ptr<const Data> data_;
    friend class FrontendCompiler;
};

// One explicitly selected entry per request: Preview never reads a separate Master closure.
// Owns snapshots and lowered values; does not retain AST, typed IR, index or providers.
// No Scene/resource registration, dynamic business loading or GPU/Wayland work.
FrontendCandidate PrepareFrontend(ModuleIndexLease, const FrontendRequest &,
                                  std::stop_token stop = {}, FrontendCompilationLimits limits = {});
} // namespace prism::runtime
