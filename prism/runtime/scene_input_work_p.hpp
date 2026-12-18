#pragma once

#include "prism/runtime/scene.hpp"
#include "prism/runtime/scene_snapshot.hpp"

#include <memory>
#include <optional>

namespace prism::runtime {
class InputSnapshotWorkflow;
class RootInputSnapshotWorkflow;

struct Scene::PreparedInputSnapshots {
    bool valid{};
    bool passthrough{};
    bool full_changed{};
    bool root_changed{};
    bool detached{};
    std::shared_ptr<const InputSnapshot> reused_full;
    std::shared_ptr<InputSnapshot> pending_full;
    std::optional<InputSnapshot> pending_root;

    std::shared_ptr<const InputSnapshot> FullSnapshot() const noexcept
    {
        return pending_full ? std::shared_ptr<const InputSnapshot>(pending_full) : reused_full;
    }
};

struct Scene::RootInputSnapshotWork {
    struct Options {
        bool force{};
        bool detached{};
        contracts::NodeId excluded{};
    };

    RootInputSnapshotWork(const Scene &owner, const InputSnapshot *source_snapshot,
                          std::shared_ptr<const InputSnapshot> reused_full, bool full_changed,
                          Options options);
    bool Advance(std::size_t budget, std::chrono::steady_clock::time_point deadline);
    PreparedInputSnapshots Take();
    std::size_t completed{};

private:
    friend class RootInputSnapshotWorkflow;
    enum class Phase { Passthrough, Node, Children, Done };

    const Scene &scene;
    const InputSnapshot *source{};
    std::shared_ptr<const InputSnapshot> reused_full_;
    bool full_changed_{};
    InputSnapshot snapshot;
    contracts::NodeId excluded;
    std::size_t cursor{}, child_cursor{};
    Phase phase{Phase::Node};
    bool detached{}, passthrough{}, failed{}, consumed{};
    std::uint64_t source_version{};
};

// Pure read-only input snapshot preparation; publication happens separately on Scene.
struct Scene::InputSnapshotWork {
    struct Options {
        bool dirty{};
        bool close_popup_unavailable{};
        bool hide_tooltip_unavailable{};
        bool detached{};
        contracts::NodeId excluded{};
        bool force_root{};
        bool include_root{true};
    };

    InputSnapshotWork(const Scene &owner, const SceneSnapshot *resolved_snapshot, Options options);
    bool Advance(std::size_t budget, std::chrono::steady_clock::time_point deadline);
    PreparedInputSnapshots Take();
    std::size_t completed{};

private:
    friend class InputSnapshotWorkflow;
    enum class Phase { Node, Children, Compare, Cleanup, Publish, Root, Done };

    const Scene &scene;
    const SceneSnapshot *resolved_{};
    Options options_{};
    InputSnapshot snapshot;
    std::shared_ptr<const InputSnapshot> previous;
    std::size_t cursor{}, child_cursor{};
    Phase phase{Phase::Node};
    bool changed{}, failed{}, consumed{};
    std::uint64_t source_version{};
    std::unique_ptr<RootInputSnapshotWork> root;
    PreparedInputSnapshots result;
};
} // namespace prism::runtime
