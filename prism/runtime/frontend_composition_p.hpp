#pragma once
#include "prism/runtime/frontend_composition.hpp"

namespace prism::runtime {
// Validate entry/path identities and shared snapshots without reopening any source.
void ValidateFrontendCompositionSources(const FrontendCompositionRequest &, std::stop_token);
void ValidateFrontendRegionSources(const FrontendTaskOutput &loading,
                                   std::span<const std::shared_ptr<const FrontendTaskOutput>>,
                                   const FrontendRegionRequest &, std::stop_token);
void ValidateUnitBindings(const LoadPlan &, const PreparedNode &, const ComponentSource &);
} // namespace prism::runtime
