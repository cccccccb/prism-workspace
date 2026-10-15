#include "../prism/src/wm/wlr_surface_projection_math.hpp"

#include <cassert>
#include <cmath>
#include <limits>

using namespace prism;

namespace {
void Near(double actual, double expected)
{
    assert(std::abs(actual - expected) < 1e-8);
}

void CheckPivotAndPerspective()
{
    const contracts::LogicalRect window{50, 40, 200, 100};
    wm::SurfaceProjectionPose pose;
    pose.plane.origin_y = 1;
    pose.projection = {40, 256};
    const auto matrix = wm::SurfaceProjectionTransform(pose, window);
    assert(matrix);
    const auto bottom_left = contracts::MapProjectivePoint(*matrix, {50, 140});
    const auto bottom_right = contracts::MapProjectivePoint(*matrix, {250, 140});
    const auto top_left = contracts::MapProjectivePoint(*matrix, {50, 40});
    const auto top_right = contracts::MapProjectivePoint(*matrix, {250, 40});
    assert(bottom_left && bottom_right && top_left && top_right);
    Near(bottom_left->x, 50);
    Near(bottom_left->y, 140);
    Near(bottom_right->x, 250);
    assert(top_left->x > 50 && top_right->x < 250 && top_left->y > 40);
    assert(top_right->x - top_left->x < bottom_right->x - bottom_left->x);

    // Padded decoration and client content use one window pivot and one matrix.
    const auto group = contracts::MapProjectiveBounds(*matrix, {30, 20, 240, 140});
    const auto content = contracts::MapProjectiveBounds(*matrix, window);
    assert(group && content && group->x < content->x && group->y < content->y);
    for (const auto point : {contracts::LogicalPoint{30, 20}, {150, 90}, {270, 160}}) {
        const auto projected = contracts::MapProjectivePoint(*matrix, point);
        assert(projected);
        const auto restored = contracts::UnmapProjectivePoint(*matrix, *projected);
        assert(restored);
        Near(restored->x, point.x);
        Near(restored->y, point.y);
    }
}

void CheckEndpointsAndValidation()
{
    wm::SurfaceProjectionPose identity;
    const contracts::LogicalRect window{100, 200, 800, 600};
    const auto matrix = wm::SurfaceProjectionTransform(identity, window);
    assert(matrix == contracts::ProjectiveTransform{});

    wm::SurfaceProjectionPose backed;
    backed.plane.scale = .9;
    backed.plane.opacity = .7;
    backed.plane.translate_y = 12;
    assert(wm::MixSurfaceProjectionPose(identity, backed, 0) == identity);
    assert(wm::MixSurfaceProjectionPose(identity, backed, 1) == backed);
    const auto middle = wm::MixSurfaceProjectionPose(identity, backed, .5);
    Near(middle.plane.scale, .95);
    Near(middle.plane.opacity, .85);
    const auto backed_matrix = wm::SurfaceProjectionTransform(backed, window);
    assert(backed_matrix);
    const auto center = contracts::MapProjectivePoint(*backed_matrix, {500, 500});
    assert(center);
    Near(center->x, 500);
    Near(center->y, 512);

    auto invalid = identity;
    invalid.plane.scale = 0;
    assert(!wm::SurfaceProjectionTransform(invalid, window));
    invalid = identity;
    invalid.plane.opacity = std::numeric_limits<double>::quiet_NaN();
    assert(!wm::ValidSurfaceProjectionPose(invalid));
    invalid = identity;
    invalid.projection = {45, 256};
    assert(!wm::SurfaceProjectionTransform(invalid, {0, 0, 100, 1000}));
    invalid.projection = {-45, 256};
    invalid.plane.origin_y = 1;
    assert(!wm::SurfaceProjectionTransform(invalid, {0, 0, 100, 1000}));
}
} // namespace

int main()
{
    CheckPivotAndPerspective();
    CheckEndpointsAndValidation();
}
