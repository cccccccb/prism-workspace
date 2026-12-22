#pragma once

#include "prism/runtime/scene_snapshot.hpp"

namespace prism::runtime {

contracts::LogicalSize MeasureTextNode(SnapshotNode &node, const ShapeText &shaper);
contracts::LogicalSize MeasureTextForWidth(SnapshotNode &node, double max_width,
                                           const ShapeText &shaper);
void ReflowSubtreeForWidth(SceneSnapshot &snapshot, contracts::NodeId id, double avail_width,
                           const ShapeText &shaper);

} // namespace prism::runtime
