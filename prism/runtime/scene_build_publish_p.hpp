#pragma once

#include "prism/runtime/frame_build.hpp"
#include "prism/runtime/scene.hpp"

#include "scene_build_p.hpp"

namespace prism::runtime {
class FrameBuildPublisher {
public:
    explicit FrameBuildPublisher(Scene &scene) noexcept;

    FrameBuildPublication Publish();

private:
    void ApplySnapshotGeometry(const Scene::BuildPreparation &work);
    void ApplyFloatingDecisions(const Scene::BuildPreparation &work);
    void ReconcileInteractionGeometry();
    void RevokeAdoptedPopupWithoutDirty();
    void FinalizePopupPublication(Scene::BuildPreparation &work,
                                  FrameBuildPublication &publication);

    Scene &scene_;
};
} // namespace prism::runtime
