#pragma once

#include "prism/runtime/scene.hpp"

#include "scene_build_p.hpp"

#include <chrono>
#include <cstddef>

namespace prism::runtime {
class FrameBuildWorkflow {
public:
    FrameBuildWorkflow(const Scene &scene, Scene::BuildPreparation &work) noexcept;

    std::size_t Advance(std::size_t budget, std::chrono::steady_clock::time_point deadline);

private:
    using Phase = Scene::BuildPreparation::Phase;
    using PhaseHandler = std::size_t (FrameBuildWorkflow::*)(std::size_t,
                                                             std::chrono::steady_clock::time_point);

    std::size_t RunStart(std::size_t, std::chrono::steady_clock::time_point);
    std::size_t RunCapture(std::size_t, std::chrono::steady_clock::time_point);
    std::size_t RunLayoutStart(std::size_t, std::chrono::steady_clock::time_point);
    std::size_t RunLayout(std::size_t, std::chrono::steady_clock::time_point);
    std::size_t RunContours(std::size_t, std::chrono::steady_clock::time_point);
    std::size_t RunAttachedContours(std::size_t, std::chrono::steady_clock::time_point);
    std::size_t RunFloating(std::size_t, std::chrono::steady_clock::time_point);
    std::size_t RunInputGeometry(std::size_t, std::chrono::steady_clock::time_point);
    std::size_t RunPresentation(std::size_t, std::chrono::steady_clock::time_point);
    std::size_t RunFlip(std::size_t, std::chrono::steady_clock::time_point);
    std::size_t RunText(std::size_t, std::chrono::steady_clock::time_point);
    std::size_t RunScrollOffsets(std::size_t, std::chrono::steady_clock::time_point);
    std::size_t RunScroll(std::size_t, std::chrono::steady_clock::time_point);
    std::size_t RunSlider(std::size_t, std::chrono::steady_clock::time_point);
    std::size_t RunInputSnapshot(std::size_t, std::chrono::steady_clock::time_point);
    std::size_t RunPopupSurface(std::size_t, std::chrono::steady_clock::time_point);
    std::size_t RunRootInputSnapshot(std::size_t, std::chrono::steady_clock::time_point);
    std::size_t RunRenderStart(std::size_t, std::chrono::steady_clock::time_point);
    std::size_t RunRender(std::size_t, std::chrono::steady_clock::time_point);
    std::size_t RunPaintStart(std::size_t, std::chrono::steady_clock::time_point);
    std::size_t RunPaint(std::size_t, std::chrono::steady_clock::time_point);

    bool EscalatePopupFallback();
    bool HandleRejectedNativePopup(const SceneSnapshot *source_snapshot);

    const Scene &scene_;
    Scene::BuildPreparation &work_;
};
} // namespace prism::runtime
