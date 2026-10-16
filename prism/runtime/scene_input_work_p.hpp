#pragma once
#include "prism/runtime/scene.hpp"

namespace prism::runtime {
// Owned by a sealed candidate Build or a synchronous call on the owner thread.
struct Scene::InputSnapshotWork {
    explicit InputSnapshotWork(Scene &owner);
    bool Advance(std::size_t budget, std::chrono::steady_clock::time_point deadline);
    std::size_t completed{};

private:
    Scene &scene;
    InputSnapshot snapshot;
    std::shared_ptr<const InputSnapshot> previous;
    std::size_t cursor{}, child_cursor{};
    enum class Phase { Node, Children, Compare, Cleanup, Publish, Done } phase{Phase::Node};
    bool changed{}, dirty{};
    void Step();
};
} // namespace prism::runtime
