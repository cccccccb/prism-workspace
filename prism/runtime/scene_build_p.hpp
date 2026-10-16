#pragma once
#include "prism/runtime/display_list_builder.hpp"
#include "prism/runtime/layout_engine.hpp"
#include "scene_input_work_p.hpp"

namespace prism::runtime {
struct Scene::BuildPreparation {
    enum class Phase {
        Start,
        Capture,
        LayoutStart,
        Layout,
        Contours,
        AttachedContours,
        Apply,
        Floating,
        InputGeometry,
        Presentation,
        Text,
        InputSnapshot,
        ScrollOffsets,
        Scroll,
        Slider,
        RenderStart,
        Render,
        PaintStart,
        Paint,
        Publish,
        Done
    };
    Phase phase{Phase::Start};
    std::size_t cursor{};
    contracts::WindowId window;
    bool input_only{}, layout_changed{}, separate_surface{}, native_visible{}, failed{};
    contracts::NodeId native_root;
    SceneSnapshot snapshot;
    std::unique_ptr<InputSnapshotWork> input;
    std::unique_ptr<LayoutWork> layout;
    std::unique_ptr<RenderTreeBuildWork> render;
    std::unique_ptr<DisplayListBuildWork> paint;
    std::unique_ptr<RenderTree> next;
    std::optional<contracts::DisplayList> result;

    void Next(Phase value)
    {
        phase = value;
        cursor = 0;
    }
};
} // namespace prism::runtime
