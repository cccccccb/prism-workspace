#pragma once
#include "prism/runtime/frontend_task.hpp"
#include <filesystem>

namespace prism::runtime {
struct FrontendCompositionUnit {
    std::string id;
    std::shared_ptr<const FrontendTaskOutput> view;
};

struct FrontendCompositionRequest {
    std::uint64_t id{};
    std::shared_ptr<const FrontendTaskOutput> loading;
    std::shared_ptr<const FrontendTaskOutput> layout;
    std::vector<FrontendCompositionUnit> critical;
    // Trusted absolute package root, recorded only; this task performs no IO.
    std::filesystem::path package_root;
    std::uint64_t result_bytes{32 * 1024 * 1024};
};

class FrontendCompositionWork;
class FrontendRegionWork;

class FrontendCompositionOutput final
    : public TaskOutput,
      public std::enable_shared_from_this<FrontendCompositionOutput> {
public:
    const std::optional<LoadDiagnostic> &Diagnostic() const noexcept;
    const LoadPlan &Plan() const;
    PreparedComponent View() const;
    std::uint64_t RetainedBytes() const noexcept override;

private:
    std::optional<LoadPlan> plan_;
    std::optional<PreparedComponent> view_;
    std::optional<LoadDiagnostic> diagnostic_;
    // Inputs stay charged to their original scheduler leases, including source receipts.
    std::shared_ptr<const FrontendTaskOutput> loading_;
    std::vector<std::shared_ptr<const FrontendTaskOutput>> provenance_;
    friend class FrontendCompositionWork;
    friend class FrontendRegionWork;
};

// Only published typed candidates are accepted. No parser, providers, file reads,
// deferred work, Scene, business module or GPU operations. Inputs retain their leases.
TaskRequest MakeFrontendCompositionTask(FrontendCompositionRequest);

struct FrontendRegionRequest {
    std::uint64_t id{};
    std::shared_ptr<const FrontendCompositionOutput> master;
    std::string component;
    std::shared_ptr<const FrontendTaskOutput> view;
};

class FrontendRegionOutput final : public TaskOutput,
                                   public std::enable_shared_from_this<FrontendRegionOutput> {
public:
    const std::optional<LoadDiagnostic> &Diagnostic() const noexcept;
    PreparedComponent View() const;
    std::uint64_t RetainedBytes() const noexcept override;

private:
    FrontendRegionRequest input_;
    std::optional<LoadDiagnostic> diagnostic_;
    friend class FrontendRegionWork;
};

// Published deferred entry: compare Master provenance and validate model contracts on worker.
TaskRequest MakeFrontendRegionTask(FrontendRegionRequest);
} // namespace prism::runtime
