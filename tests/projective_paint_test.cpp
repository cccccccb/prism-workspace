#include "prism/contracts/display_list_validation.hpp"
#include "prism/render_skia/raster_renderer.hpp"
#include "prism/runtime/subtree_paint.hpp"
#include "prism/runtime/task_motion.hpp"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

using namespace prism;

namespace {
constexpr int width = 256, height = 160;
constexpr contracts::LogicalRect panel{64, 40, 128, 80};
using Pixels = std::vector<std::uint32_t>;

contracts::ProjectiveTransform Matrix(double angle)
{
    runtime::VisualPresentation value;
    value.rotate_x_degrees = angle;
    value.perspective_distance = 256;
    value.origin_y = 1;
    return std::get<contracts::PushProjectiveTransform>(runtime::PaintTransform(panel, value))
        .matrix;
}

void Near(double actual, double expected)
{
    assert(std::abs(actual - expected) < 1e-7);
}

void CheckMappingAndVisiblePlane()
{
    const auto matrix = Matrix(40);
    const auto left_top = contracts::MapProjectivePoint(matrix, {64, 40});
    const auto right_top = contracts::MapProjectivePoint(matrix, {192, 40});
    const auto left_bottom = contracts::MapProjectivePoint(matrix, {64, 120});
    const auto right_bottom = contracts::MapProjectivePoint(matrix, {192, 120});
    assert(left_top && right_top && left_bottom && right_bottom);
    Near(left_bottom->x, 64);
    Near(left_bottom->y, 120);
    Near(right_bottom->x, 192);
    assert(left_top->x > 64 && right_top->x < 192 && left_top->y > 40);
    // A uniform scale cannot preserve the bottom width while narrowing only the top.
    assert(right_top->x - left_top->x < right_bottom->x - left_bottom->x);
    for (const auto point : {contracts::LogicalPoint{64, 40}, contracts::LogicalPoint{128, 80},
                             contracts::LogicalPoint{192, 120}}) {
        const auto mapped = contracts::MapProjectivePoint(matrix, point);
        const auto restored = contracts::UnmapProjectivePoint(matrix, *mapped);
        assert(restored);
        Near(restored->x, point.x);
        Near(restored->y, point.y);
    }
    const auto bounds = contracts::MapProjectiveBounds(matrix, panel);
    assert(bounds && bounds->x <= left_bottom->x && bounds->y <= left_top->y);

    auto horizon = contracts::ProjectiveTransform{};
    horizon.values[7] = -.01;
    assert(!contracts::MapProjectiveBounds(horizon, {0, 90, 20, 20}));
    assert(!contracts::MapProjectivePoint(horizon, {1, 100}));
    assert(!contracts::MapProjectivePoint(horizon, {1, 110}));
    assert(!contracts::UnmapProjectivePoint(horizon, {0, -1100}));
    auto singular = matrix;
    singular.values[0] = singular.values[1] = singular.values[2] = 0;
    assert(!contracts::InvertProjectiveTransform(singular));
    auto invalid = matrix;
    invalid.values[3] = std::numeric_limits<double>::quiet_NaN();
    assert(!contracts::InvertProjectiveTransform(invalid));
    assert(!contracts::MapProjectiveBounds(invalid, panel));
}

template <class Function> void Reject(Function call)
{
    bool rejected = false;
    try {
        call();
    } catch (const std::invalid_argument &) {
        rejected = true;
    }
    assert(rejected);
}

void CheckValidationAndEndpoints()
{
    contracts::DisplayList list{{1},
                                1,
                                {contracts::PushProjectiveTransform{Matrix(20)},
                                 contracts::FillRect{panel, {200, 80, 40, 255}},
                                 contracts::PopTransform{}}};
    contracts::ValidateDisplayList(list);
    auto bad = list;
    bad.commands.back() = contracts::PopClip{};
    Reject([&] { contracts::ValidateDisplayList(bad); });
    bad = list;
    std::get<contracts::PushProjectiveTransform>(bad.commands.front()).matrix.values.fill(0);
    Reject([&] { contracts::ValidateDisplayList(bad); });
    bad = list;
    bad.commands.pop_back();
    Reject([&] { contracts::ValidateDisplayList(bad); });
    bad.commands.assign(257, list.commands.front());
    Reject([&] { contracts::ValidateDisplayList(bad); });

    runtime::TaskMotionSpec spec;
    spec.geometry = contracts::TaskMotionGeometry{};
    spec.geometry->panel_projection = contracts::TaskMotionGeometry::PanelProjection{16, 900};
    const auto hidden = runtime::EvaluateTaskMotionPresentation(spec, 0);
    const auto middle = runtime::EvaluateTaskMotionPresentation(spec, .25);
    const auto open = runtime::EvaluateTaskMotionPresentation(spec, 1);
    Near(hidden.panel.rotate_x_degrees, 16);
    Near(middle.panel.rotate_x_degrees, 12);
    assert(std::holds_alternative<contracts::PushProjectiveTransform>(
        runtime::PaintTransform(panel, middle.panel)));
    assert(std::holds_alternative<contracts::PushTransform>(
        runtime::PaintTransform(panel, open.panel)));
    assert(open.panel.rotate_x_degrees == 0 && open.panel.scale_x == 1 && open.panel.scale_y == 1 &&
           open.panel.translate_x == 0 && open.panel.translate_y == 0 && open.panel.opacity == 1);

    auto unsafe = middle.panel;
    unsafe.rotate_x_degrees = -45;
    unsafe.perspective_distance = 256;
    Reject([&] { runtime::PaintTransform({0, 0, 200, 2000}, unsafe); });
}

contracts::DisplayList List(double angle, bool shadow = false, bool hard_clip = false)
{
    contracts::DisplayList list{{1},
                                1,
                                {contracts::PushClipRoundedRect{{16, 12, 224, 136}, 10},
                                 contracts::PushProjectiveTransform{Matrix(angle)},
                                 contracts::PushOpacity{.5}}};
    if (shadow) {
        list.commands.emplace_back(
            contracts::RoundedRectShadow{panel, 8, 5, 3, {0, 0, 0, 180}, false});
    }
    if (hard_clip) {
        list.commands.emplace_back(contracts::PushClipRect{panel});
    } else {
        list.commands.emplace_back(contracts::PushClipRoundedRect{panel, 8});
    }
    list.commands.emplace_back(contracts::FillRect{panel, {200, 80, 40, 255}});
    list.commands.emplace_back(contracts::FillRect{{100, 40, 92, 80}, {40, 180, 80, 255}});
    list.commands.emplace_back(contracts::PopClip{});
    list.commands.emplace_back(contracts::PopOpacity{});
    list.commands.emplace_back(contracts::PopTransform{});
    list.commands.emplace_back(contracts::PopClip{});
    return list;
}

Pixels Render(render_skia::RasterRenderer &renderer, const contracts::DisplayList &list)
{
    Pixels pixels(width * height);
    assert(renderer.Render(list, pixels.data(), width, height, width * 4));
    return pixels;
}

bool Contains(const contracts::DamageRegion &damage, int x, int y)
{
    if (damage.full) {
        return true;
    }
    for (const auto &rect : damage.rects) {
        if (x >= rect.x && y >= rect.y && x < rect.x + rect.width && y < rect.y + rect.height) {
            return true;
        }
    }
    return false;
}

void CheckRepair(render_skia::RasterRenderer &renderer, const contracts::DisplayList &before,
                 const contracts::DisplayList &after, bool full)
{
    const auto old = Render(renderer, before);
    const auto expected = Render(renderer, after);
    const auto damage =
        renderer.CompareDamage(&before, after, width, height, renderer.ResourceEpoch());
    assert(damage.full == full && (full || !damage.rects.empty()));
    auto repaired = old;
    assert(renderer.Render(after, repaired.data(), width, height, width * 4, damage));
    assert(repaired == expected);
    std::size_t changed = 0;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            if (old[y * width + x] != expected[y * width + x]) {
                assert(Contains(damage, x, y));
                ++changed;
            }
        }
    }
    assert(changed > 0);
}

void CheckPixelsClippingAndRepair()
{
    render_skia::RasterRenderer renderer("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf");
    assert(renderer.Ready());
    const auto pixels = Render(renderer, List(40));
    assert(pixels[80 * width + 128] == 0x80145A28); // Overlap is grouped once at 0.5.
    assert(pixels[40 * width + 64] == 0);           // Original top-left moved inward/downward.
    assert(pixels[115 * width + 75] != 0);
    assert(pixels[0] == 0);
    CheckRepair(renderer, List(40), List(8), false);
    CheckRepair(renderer, List(40, true), List(8, true), true);
    CheckRepair(renderer, List(40, false, true), List(8, false, true), true);

    auto horizon = List(40);
    std::get<contracts::PushProjectiveTransform>(horizon.commands[1]).matrix.values = {
        1, 0, 0, 0, 1, 0, 0, -.01, 1};
    const auto normal = List(40);
    assert(renderer.CompareDamage(&normal, horizon, width, height, renderer.ResourceEpoch()).full);

    auto nested = List(20);
    nested.commands.insert(nested.commands.begin(), contracts::PushTransform{{1, 0, 9, 0, 1, 3}});
    nested.commands.emplace_back(contracts::PopTransform{});
    const auto shifted = Render(renderer, nested);
    const auto original = Render(renderer, List(20));
    assert(shifted[83 * width + 137] == original[80 * width + 128]);
}
} // namespace

int main()
{
    CheckMappingAndVisiblePlane();
    CheckValidationAndEndpoints();
    CheckPixelsClippingAndRepair();
    std::cout << "PASS projective mapping/inverse, versioned task endpoints, CPU trapezoid/group "
                 "opacity, stationary clip, old/new repair and conservative blur/horizon gates\n";
}
