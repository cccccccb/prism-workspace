#include "paint_replay_plan_p.hpp"
#include "render_geometry_p.hpp"
#include <variant>

namespace prism::render_skia::detail {
namespace {
bool Push(const contracts::DrawCommand &command)
{
    return std::holds_alternative<contracts::PushClipRect>(command) ||
           std::holds_alternative<contracts::PushClipRoundedRect>(command) ||
           std::holds_alternative<contracts::PushClipContour>(command) ||
           std::holds_alternative<contracts::PushTransform>(command) ||
           std::holds_alternative<contracts::PushProjectiveTransform>(command) ||
           std::holds_alternative<contracts::PushOpacity>(command);
}

bool Pop(const contracts::DrawCommand &command)
{
    return std::holds_alternative<contracts::PopClip>(command) ||
           std::holds_alternative<contracts::PopTransform>(command) ||
           std::holds_alternative<contracts::PopOpacity>(command);
}

void Join(PaintReplayRange &parent, const PaintReplayRange &child)
{
    parent.opacity_count += child.opacity_count;
    if (!child.ink) {
        parent.ink.reset();
    } else if (parent.ink) {
        parent.ink->join(*child.ink);
    }
}

struct Scope {
    std::size_t begin;
    SkMatrix matrix;
};
} // namespace

std::vector<PaintReplayRange>
PlanPaintReplay(std::span<const contracts::DrawCommand *const> commands,
                const ResourceTable &resources)
{
    std::vector<PaintReplayRange> ranges(commands.size());
    std::vector<Scope> scopes;
    SkMatrix matrix = SkMatrix::I();
    for (std::size_t index = 0; index < commands.size(); ++index) {
        const auto &command = *commands[index];
        auto &range = ranges[index];
        range.end = index + 1;
        if (Push(command)) {
            range.ink = SkRect::MakeEmpty();
            range.opacity_count = std::holds_alternative<contracts::PushOpacity>(command);
            scopes.push_back({index, matrix});
            if (const auto *transform = std::get_if<contracts::PushTransform>(&command)) {
                matrix = SkMatrix::Concat(matrix, TransformMatrix(*transform));
            } else if (const auto *projective =
                           std::get_if<contracts::PushProjectiveTransform>(&command)) {
                matrix = SkMatrix::Concat(matrix, TransformMatrix(*projective));
            }
            continue;
        }
        if (Pop(command)) {
            const auto scope = scopes.back();
            scopes.pop_back();
            matrix = scope.matrix;
            auto &group = ranges[scope.begin];
            group.end = index + 1;
            if (!scopes.empty()) {
                Join(ranges[scopes.back().begin], group);
            }
            // A closing command must execute unless its complete scope was skipped.
            continue;
        }

        SkRect ink;
        SkMatrix inverse;
        if (matrix.invert(&inverse) && DeviceInkBounds(command, resources, matrix, &ink)) {
            if (!ink.isEmpty()) {
                // Device-space AA and hinted glyph guard, also under downscale.
                ink.outset(2, 2);
            }
            if (ink.isFinite()) {
                range.ink = ink;
            }
        }
        if (!scopes.empty()) {
            Join(ranges[scopes.back().begin], range);
        }
    }
    return ranges;
}

bool OutsideRepair(const PaintReplayRange &range, const contracts::DamageRegion &repair)
{
    if (repair.full || !range.ink) {
        return false;
    }
    for (const auto &rect : repair.rects) {
        if (SkRect::Intersects(*range.ink,
                               SkRect::MakeXYWH(rect.x, rect.y, rect.width, rect.height))) {
            return false;
        }
    }
    return true;
}
} // namespace prism::render_skia::detail
