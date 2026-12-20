#pragma once

#include "prism/contracts/display_list.hpp"
#include "prism/runtime/input_snapshot.hpp"
#include "prism/runtime/popup_surface.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace prism::runtime {
enum class FrameBuildPublishStatus : std::uint8_t { Published, Empty, InputOnly, Stale };

struct FrameBuildPopupConfig {
    std::uint64_t parent_configure_generation{};
    double scale{1.0};
    bool has_configure{};
    PopupSurfaceIdentity identity{};
    PopupSurfaceConfigure configure{};
    std::shared_ptr<const PopupSurfaceRequest> configured_request;
    std::shared_ptr<const PopupSurfaceRequest> rejected_request;
};

struct FrameBuildOptions {
    std::optional<FrameBuildPopupConfig> popup;
};

struct FrameBuildPublication {
    FrameBuildPublishStatus status{FrameBuildPublishStatus::Stale};
    std::optional<contracts::DisplayList> display_list;
    std::shared_ptr<const InputSnapshot> input_snapshot;
    std::optional<PopupSurfaceRequest> popup_surface_request;
    std::optional<PopupSurfacePlan> popup_surface_plan;
    bool separate_surface_excluded{};
    bool popup_inline_rendered{};
    bool popup_adoption_revoked{};
    bool popup_fallback_rejected{};
    std::optional<PopupSurfaceIdentity> rejected_popup_identity;
    std::string popup_diagnostic;
};
} // namespace prism::runtime
