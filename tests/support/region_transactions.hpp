#pragma once
#include "prism/runtime/region_transaction.hpp"
#include <stdexcept>

namespace prism::tests {
// Synchronous fixture driver, deliberately unavailable to production callers.
inline void FinishRegionPreparation(runtime::Scene &scene,
                                    runtime::PreparedRegionTransaction &prepared)
{
    for (std::size_t turn = 0; turn < 65536 && !prepared.Ready(); ++turn) {
        scene.AdvanceRegions(prepared, 128, std::chrono::steady_clock::time_point::max());
    }
    if (!prepared.Ready()) {
        throw std::runtime_error("Region fixture did not finish preparation");
    }
}

inline bool PrepareLayoutForTest(runtime::PreparedRegionTransaction &prepared,
                                 const runtime::Scene &owner, const runtime::BindingValues &values,
                                 std::string *diagnostic = nullptr)
{
    try {
        prepared.BeginLayout(owner, values);
        for (std::size_t turn = 0; turn < 65536; ++turn) {
            if (prepared.AdvanceLayout(owner, 128, std::chrono::steady_clock::time_point::max())) {
                if (diagnostic) {
                    diagnostic->clear();
                }
                return true;
            }
        }
        throw std::runtime_error("Layout fixture did not finish preparation");
    } catch (const std::exception &error) {
        if (diagnostic) {
            *diagnostic = error.what();
        }
        return false;
    }
}

inline std::unique_ptr<runtime::PreparedRegionTransaction>
PrepareReadyForTest(runtime::Scene &scene, std::span<const runtime::RegionUpdate> updates,
                    const runtime::BindingValues &values, bool replacement = false)
{
    auto prepared = scene.PrepareRegions(updates, values, replacement);
    FinishRegionPreparation(scene, *prepared);
    return prepared;
}

inline bool CommitRegionsForTest(runtime::Scene &scene,
                                 runtime::PreparedRegionTransaction &prepared,
                                 const runtime::BindingValues &values,
                                 std::string *diagnostic = nullptr)
{
    try {
        prepared.BeginValidation(scene, values);
        for (std::size_t turn = 0; turn < 65536; ++turn) {
            if (prepared.AdvanceValidation(scene, 128,
                                           std::chrono::steady_clock::time_point::max())) {
                return scene.CommitRegions(prepared, values, diagnostic);
            }
        }
        throw std::runtime_error("Publication validation fixture did not finish");
    } catch (const std::exception &error) {
        if (diagnostic) {
            *diagnostic = error.what();
        }
        return false;
    }
}

inline bool ApplyBindingsForTest(runtime::Scene &scene, const runtime::BindingValues &values,
                                 std::string *diagnostic = nullptr)
{
    try {
        auto prepared = scene.PrepareBindings(values);
        FinishRegionPreparation(scene, *prepared);
        return CommitRegionsForTest(scene, *prepared, values, diagnostic);
    } catch (const std::exception &error) {
        if (diagnostic) {
            *diagnostic = error.what();
        }
        return false;
    }
}

inline bool ApplyRegionsForTest(runtime::Scene &scene,
                                std::span<const runtime::RegionUpdate> updates,
                                const runtime::BindingValues &values, bool replacement,
                                std::string *diagnostic)
{
    try {
        auto prepared = PrepareReadyForTest(scene, updates, values, replacement);
        return CommitRegionsForTest(scene, *prepared, values, diagnostic);
    } catch (const std::exception &error) {
        if (diagnostic) {
            *diagnostic = error.what();
        }
        return false;
    }
}

inline bool MountRegionsForTest(runtime::Scene &scene,
                                std::span<const runtime::RegionUpdate> updates,
                                const runtime::BindingValues &values,
                                std::string *diagnostic = nullptr)
{
    return ApplyRegionsForTest(scene, updates, values, false, diagnostic);
}

inline bool ReplaceRegionsForTest(runtime::Scene &scene,
                                  std::span<const runtime::RegionUpdate> updates,
                                  const runtime::BindingValues &values,
                                  std::string *diagnostic = nullptr)
{
    return ApplyRegionsForTest(scene, updates, values, true, diagnostic);
}
} // namespace prism::tests
