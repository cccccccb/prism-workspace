#pragma once

#include "prism/runtime/render_tree.hpp"
#include "prism/runtime/scene_snapshot.hpp"
#include "prism/ui/ui_schema.hpp"

#include <array>
#include <cstddef>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace prism::runtime {

struct MeasureContext {
    SceneSnapshot &snapshot;
    const ShapeText &shaper;
    contracts::LogicalSize children_natural{};
    std::size_t visible_children{0};
};

struct LayoutPlacement {
    contracts::NodeId id{};
    contracts::LogicalRect bounds{};
};

struct LayoutContext {
    SceneSnapshot &snapshot;
    const ShapeText &shaper;
    contracts::LogicalRect outer_bounds{};
    contracts::LogicalRect inner_bounds{};
    std::span<const contracts::NodeId> children;
    std::vector<LayoutPlacement> &out;
};

struct VisualEmitContext {
    const SceneSnapshot &snapshot;
    const SnapshotNode &node;
    double corner_radius{0.0};
    std::vector<Visual> &out;
};

struct ControlBehavior {
    using MeasureFn = contracts::LogicalSize (*)(MeasureContext &, SnapshotNode &);
    using MeasureForWidthFn = contracts::LogicalSize (*)(MeasureContext &, SnapshotNode &,
                                                         double max_width);
    using LayoutChildrenFn = void (*)(LayoutContext &, SnapshotNode &);
    using EmitVisualsFn = void (*)(VisualEmitContext &);

    MeasureFn measure{nullptr};
    MeasureForWidthFn measure_for_width{nullptr};
    LayoutChildrenFn layout_children{nullptr};
    EmitVisualsFn emit_visuals{nullptr};
    bool is_leaf_measure{false};
};

// O(1) trait registry for all built-in controls plus dynamic custom control extension point.
class ControlRegistry {
public:
    static ControlRegistry &Global() noexcept;

    const ControlBehavior &BehaviorFor(Kind kind) const noexcept;
    bool RegisterCustomControl(std::string name, ControlBehavior behavior);
    const ControlBehavior *FindCustomControl(std::string_view name) const noexcept;

private:
    ControlRegistry();

    std::array<ControlBehavior, ui::kControlCount> builtins_{};
    std::map<std::string, ControlBehavior, std::less<>> custom_;
};

} // namespace prism::runtime
