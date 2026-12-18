#pragma once

#include "prism/runtime/scene.hpp"
#include "prism/runtime/scene_snapshot.hpp"

#include "scene_build_p.hpp"

#include <optional>
#include <utility>
#include <vector>

namespace prism::runtime {
class SnapshotHitTester {
public:
    SnapshotHitTester(const Scene &scene, const SceneSnapshot &snapshot, bool separate_surface,
                      contracts::NodeId native_root, bool close_popup_unavailable) noexcept;

    std::optional<HitResult> HitTest(contracts::LogicalPoint point) const;

private:
    std::optional<HitResult> HitNode(contracts::NodeId id, contracts::LogicalPoint point) const;

    const Scene &scene_;
    const SceneSnapshot &snapshot_;
    bool separate_surface_{};
    contracts::NodeId native_root_{};
    bool close_popup_unavailable_{};
};

class ProjectedStateAccumulator {
public:
    explicit ProjectedStateAccumulator(const Scene &scene) noexcept;

    void Reserve(std::size_t count);
    void SeedTargets(const std::vector<contracts::NodeId> &targets);
    InteractionState *FindOrAdd(contracts::NodeId id);
    std::vector<std::pair<contracts::NodeId, InteractionState>> Take() noexcept;

private:
    const Scene &scene_;
    std::vector<std::pair<contracts::NodeId, InteractionState>> entries_;
};

class ProjectedInputEvaluator {
public:
    ProjectedInputEvaluator(const Scene &scene, const Scene::BuildPreparation &work);

    std::vector<std::pair<contracts::NodeId, InteractionState>> Evaluate();

private:
    using ChannelContributor = void (ProjectedInputEvaluator::*)(ProjectedStateAccumulator &) const;

    bool IsAvailable(contracts::NodeId id) const;
    void ResolvePointerHits();
    void ResolveFocusTargets();
    void ResolveTouchHits();

    void ApplyPointerChannel(ProjectedStateAccumulator &accumulator) const;
    void ApplySliderChannel(ProjectedStateAccumulator &accumulator) const;
    void ApplyFocusChannel(ProjectedStateAccumulator &accumulator) const;
    void ApplyKeyChannel(ProjectedStateAccumulator &accumulator) const;
    void ApplyTouchChannel(ProjectedStateAccumulator &accumulator) const;

    const Scene &scene_;
    const Scene::BuildPreparation &work_;
    const Scene::Node *closed_popup_{};
    SnapshotHitTester hit_tester_;
    std::vector<contracts::NodeId> projected_hovered_;
    std::vector<Scene::InputState::Focus> projected_focus_;
    std::vector<bool> projected_touch_inside_;
};
} // namespace prism::runtime
