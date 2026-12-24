#pragma once

#include "prism/contracts/display_list.hpp"
#include "prism/runtime/render_tree.hpp"

namespace prism::runtime {

// Emits a clipped glyph-level text transition directly as flat DrawGlyphRuns
// (zero extra Scene nodes, zero Skia saveLayer/PushOpacity).
void EmitTransitionTextVisual(const RenderNode &node, const TextVisual &text,
                              contracts::ResourceId font, contracts::DisplayList &out);

} // namespace prism::runtime
