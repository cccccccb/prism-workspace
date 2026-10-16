#pragma once
#include "prism/runtime/scene.hpp"

namespace prism::runtime {
struct Scene::RootInputSnapshotWork {
    explicit RootInputSnapshotWork(Scene &owner, bool force = false,
                                   std::shared_ptr<const InputSnapshot> pending = {});
    bool Advance(std::size_t budget, std::chrono::steady_clock::time_point deadline);
    std::size_t completed{};

private:
    Scene &scene;
    std::shared_ptr<const InputSnapshot> source;
    InputSnapshot snapshot;
    contracts::NodeId excluded;
    std::size_t cursor{}, child_cursor{};
    bool detached{}, done{}, copying_children{}, passthrough{}, failed{};
    std::uint64_t source_version{};
    void Step();
};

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
    enum class Phase { Node, Children, Compare, Cleanup, Publish, Root, Done } phase{Phase::Node};
    bool changed{}, dirty{}, failed{};
    std::uint64_t source_version{};
    std::unique_ptr<RootInputSnapshotWork> root;
    void Step();
};
} // namespace prism::runtime
