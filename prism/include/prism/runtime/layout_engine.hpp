#pragma once
#include "prism/runtime/scene_snapshot.hpp"
#include <chrono>
#include <memory>

namespace prism::runtime {
// Exclusive work on a caller-owned snapshot, never a live Scene. The snapshot must
// outlive this work and must not be read or mutated until Ready. Shaping is
// borrowed synchronously by Advance and is not retained between owner turns.
class LayoutWork {
public:
    LayoutWork(SceneSnapshot &, contracts::LogicalSize viewport);
    LayoutWork(SceneSnapshot &, contracts::NodeId root, contracts::LogicalRect bounds);
    ~LayoutWork();
    LayoutWork(const LayoutWork &) = delete;
    LayoutWork &operator=(const LayoutWork &) = delete;
    bool Advance(const ShapeText &, std::size_t max_work,
                 std::chrono::steady_clock::time_point deadline);
    bool Ready() const noexcept;
    std::size_t CompletedWork() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class LayoutEngine {
public:
    static void Compute(SceneSnapshot &snapshot, contracts::LogicalSize viewport,
                        const ShapeText &shaper);
    static void ComputeSubtree(SceneSnapshot &snapshot, contracts::NodeId root,
                               contracts::LogicalRect bounds, const ShapeText &shaper);
    static contracts::LogicalSize MeasureContent(SceneSnapshot &snapshot,
                                                 contracts::LogicalSize min_size,
                                                 contracts::LogicalSize max_size,
                                                 const ShapeText &shaper);
};
} // namespace prism::runtime
