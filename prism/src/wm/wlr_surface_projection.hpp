#pragma once

#include "wlr_surface_projection_math.hpp"

#include <cstdint>
#include <memory>
#include <optional>

struct wlr_allocator;
struct wlr_renderer;
struct wlr_scene_node;
struct wlr_surface;

namespace prism::wm {
class SurfaceEffects;
struct WlrXdgPopup;
struct WlrXdgView;

// WM-owned GPU presentation of the latest complete scene content of one window.
// Native scene/output helpers still own buffer/fence submission and damage.
class SurfaceProjection {
public:
    struct WorkCounters {
        // Offscreen work only. Native output composition also issues alpha-zero
        // draws for enabled client leaves; allocation is not a physical VRAM cap.
        std::uint64_t group_pass_attempts{}, projection_pass_attempts{};
        std::uint64_t group_passes{}, projection_passes{}, group_pixels{}, projection_pixels{};
        std::uint64_t group_cache_hits{};
        std::uint64_t source_leaves{}, allocations{}, failures{}, source_commits{};
        std::uint64_t frame_callbacks{}, presentation_samples{};
    };

    SurfaceProjection(wlr_renderer *, wlr_allocator *, double render_scale = 1.0);
    ~SurfaceProjection();
    SurfaceProjection(const SurfaceProjection &) = delete;
    SurfaceProjection &operator=(const SurfaceProjection &) = delete;

    bool Start(WlrXdgView *, SurfaceEffects *, SurfaceProjectionPose from,
               SurfaceProjectionPose target, const contracts::MotionTransition &);
    bool StartViewExit(WlrXdgView *, SurfaceEffects *, SurfaceProjectionPose from,
                       SurfaceProjectionPose target, const contracts::MotionTransition &,
                       std::optional<contracts::LogicalRect> bounds_override = std::nullopt);
    bool StartPopup(WlrXdgPopup *, SurfaceEffects *, SurfaceProjectionPose from,
                    SurfaceProjectionPose target, const contracts::MotionTransition &);
    bool StartPopupExit(WlrXdgPopup *, SurfaceEffects *, SurfaceProjectionPose from,
                        SurfaceProjectionPose target, const contracts::MotionTransition &);
    // Retarget from the last successfully submitted pose, including interruptions.
    bool Retarget(SurfaceProjectionPose target, const contracts::MotionTransition &);
    // Call before unmap/destroy. Only the last valid GPU group survives the source.
    void Freeze();
    // Call before SurfaceEffects updates, then Prepare after that update.
    void RestoreNative();
    bool Prepare(SurfaceEffects *);
    // True only when the terminal pose was included in a successful output commit.
    bool SubmittedFrame(bool success);
    bool NeedsFrame() const noexcept;
    bool Finished() const noexcept;
    WlrXdgView *View() const noexcept;
    WlrXdgPopup *Popup() const noexcept;
    SurfaceProjectionPose SubmittedPose() const noexcept;
    bool OwnsNode(const wlr_scene_node *) const noexcept;
    wlr_surface *Hit(double x, double y, double &sx, double &sy) const;
    bool Position(wlr_surface *, double x, double y, double &sx, double &sy) const;
    const WorkCounters &Counters() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace prism::wm
