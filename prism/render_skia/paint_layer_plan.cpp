#include "paint_layer_plan_p.hpp"

#include "include/core/SkMatrix.h"
#include "include/core/SkRRect.h"
#include "include/core/SkRegion.h"
#include "opacity_layers_p.hpp"
#include "render_geometry_p.hpp"
#include "resource_table_p.hpp"
#include "src/core/SkImageFilterTypes.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <variant>

namespace prism::render_skia::detail {
namespace {
bool IntegerTranslation(const SkMatrix &matrix)
{
    return matrix.isFinite() && matrix.isTranslate() &&
           matrix.getTranslateX() == std::floor(matrix.getTranslateX()) &&
           matrix.getTranslateY() == std::floor(matrix.getTranslateY()) &&
           std::abs(matrix.getTranslateX()) <= 1e6 && std::abs(matrix.getTranslateY()) <= 1e6;
}

struct Clip {
    std::shared_ptr<const Clip> previous;
    std::optional<SkRRect> rounded;
    std::optional<SkIRect> rectangle;
};

struct State {
    SkMatrix matrix{SkMatrix::I()};
    std::shared_ptr<const Clip> clip;
    bool visible{true};
    bool isolation{};
};

bool Push(const contracts::DrawCommand &command)
{
    return std::holds_alternative<contracts::PushTransform>(command) ||
           std::holds_alternative<contracts::PushProjectiveTransform>(command) ||
           std::holds_alternative<contracts::PushOpacity>(command) ||
           std::holds_alternative<contracts::PushClipRect>(command) ||
           std::holds_alternative<contracts::PushClipRoundedRect>(command) ||
           std::holds_alternative<contracts::PushClipContour>(command);
}

bool Pop(const contracts::DrawCommand &command)
{
    return std::holds_alternative<contracts::PopClip>(command) ||
           std::holds_alternative<contracts::PopTransform>(command) ||
           std::holds_alternative<contracts::PopOpacity>(command);
}

void Apply(const contracts::DrawCommand &command, State &state)
{
    if (const auto *transform = std::get_if<contracts::PushTransform>(&command)) {
        state.matrix = SkMatrix::Concat(state.matrix, TransformMatrix(*transform));
    } else if (const auto *transform = std::get_if<contracts::PushProjectiveTransform>(&command)) {
        state.matrix = SkMatrix::Concat(state.matrix, TransformMatrix(*transform));
    } else if (const auto *opacity = std::get_if<contracts::PushOpacity>(&command)) {
        state.visible = state.visible && opacity->opacity > 0;
        state.isolation = state.isolation || (opacity->opacity > 0 && opacity->opacity < 1);
    } else {
        auto clip = std::make_shared<Clip>();
        clip->previous = state.clip;
        if (const auto *rect = std::get_if<contracts::PushClipRect>(&command);
            rect && state.matrix.rectStaysRect()) {
            SkIRect bounds;
            HardClipBounds(rect->bounds, state.matrix).roundOut(&bounds);
            clip->rectangle = bounds;
        } else if (const auto *rounded = std::get_if<contracts::PushClipRoundedRect>(&command);
                   rounded && IntegerTranslation(state.matrix)) {
            SkRRect shape;
            shape.setRectXY(state.matrix.mapRect(ToSkRect(rounded->bounds)), rounded->radius,
                            rounded->radius);
            clip->rounded = shape;
        }
        state.clip = std::move(clip);
    }
}

bool FullInk(std::span<const contracts::DrawCommand *const> commands,
             const ResourceTable &resources, PaintLayerCandidate &candidate, std::size_t &work)
{
    State state;
    std::vector<State> stack;
    SkRect ink = SkRect::MakeEmpty();
    for (const auto *command : commands) {
        if (++work > 100000) {
            return false;
        }
        // These operations can allocate additional filter/isolation surfaces.
        // The first policy only budgets a dedicated color/stencil backing.
        if (const auto *opacity = std::get_if<contracts::PushOpacity>(command);
            opacity && opacity->opacity > 0 && opacity->opacity < 1) {
            return false;
        }
        if (const auto *shadow = std::get_if<contracts::RoundedRectShadow>(command);
            shadow && shadow->blur > 0) {
            return false;
        }
        if (const auto *shadow = std::get_if<contracts::ContourShadow>(command);
            shadow && shadow->blur > 0) {
            return false;
        }
        if (Push(*command)) {
            stack.push_back(state);
            Apply(*command, state);
            if (!IntegerTranslation(state.matrix)) {
                return false;
            }
        } else if (Pop(*command)) {
            state = stack.back();
            stack.pop_back();
        } else if (state.visible) {
            SkRect drawn;
            if (!DeviceInkBounds(*command, resources, state.matrix, &drawn)) {
                return false;
            }
            if (!drawn.isEmpty()) {
                ink.join(drawn);
                ++candidate.draws;
                if (const auto *run = std::get_if<contracts::DrawGlyphRun>(command)) {
                    candidate.glyphs += run->glyphs.size();
                }
            }
        }
    }
    return !ink.isEmpty() && ink.isFinite();
}

bool ClipSafe(const State &state, const SkIRect &device_bounds)
{
    auto device = SkRect::Make(device_bounds);
    // A further guard proves all cached ink is inside ancestor AA coverage.
    // A bounding box of a contour alone cannot establish containment.
    device.outset(2, 2);
    for (auto clip = state.clip; clip; clip = clip->previous) {
        if (clip->rectangle) {
            if (!clip->rectangle->contains(device_bounds)) {
                return false;
            }
        } else if (!clip->rounded || !clip->rounded->contains(device)) {
            return false;
        }
    }
    return true;
}

bool RasterOrigin(const State &state, const std::optional<SkRect> &hint, const SkRegion &coverage,
                  PaintLayerCandidate &candidate)
{
    if (!hint || hint->isEmpty() || !hint->isFinite()) {
        return false;
    }
    const auto device = skif::RoundOut(state.matrix.mapRect(*hint));
    if (!coverage.contains(device) || !ClipSafe(state, device)) {
        return false;
    }
    // Native saveLayer uses this same full, unclipped hint. Its effective
    // raster CTM is entryTranslation-deviceOrigin, exactly the integer
    // -localOrigin checked at capture. Cropping changes float/glyph phase.
    candidate.bounds = device.makeOffset(-static_cast<int>(state.matrix.getTranslateX()),
                                         -static_cast<int>(state.matrix.getTranslateY()));
    return true;
}

std::map<std::size_t, PaintLayerCandidate> Boundaries(const contracts::PaintCommandView &view,
                                                      std::span<const std::size_t> opacity_prefix)
{
    std::map<std::size_t, PaintLayerCandidate> result;
    for (const auto &range : view.Instances()) {
        const auto &scopes = range.instance->scopes;
        for (std::size_t i = 0; i < scopes.size(); ++i) {
            const auto *opacity = std::get_if<contracts::PushOpacity>(&scopes[i]);
            if (!opacity || opacity->opacity <= 0) {
                continue;
            }

            const bool opaque_boundary = opacity->opacity >= 1 && range.instance->content &&
                                         range.instance->content->local_ink.has_value();
            if (opacity->opacity >= 1 && !opaque_boundary) {
                continue;
            }
            PaintLayerCandidate candidate;
            candidate.instance = range.instance;
            candidate.suffix.assign(scopes.begin() + i + 1, scopes.end());
            candidate.first = range.begin + i;
            candidate.last = range.end - i - 1;
            candidate.opacity = static_cast<float>(opacity->opacity);
            candidate.explicit_opaque_boundary = opaque_boundary;
            candidate.opacity_count =
                opacity_prefix[candidate.last + 1] - opacity_prefix[candidate.first];
            result.emplace(candidate.first, std::move(candidate));
            break;
        }
    }
    return result;
}
} // namespace

std::vector<PaintLayerCandidate> PlanPaintLayers(const contracts::PaintCommandView &view,
                                                 std::span<const std::optional<SkRect>> hints,
                                                 const ResourceTable &resources, int width,
                                                 int height, const contracts::DamageRegion &repair,
                                                 const PaintCacheOptions &options,
                                                 PaintCacheStats &stats)
{
    const auto commands = view.Commands();
    SkRegion coverage;
    if (repair.full) {
        coverage.setRect(SkIRect::MakeWH(width, height));
    } else {
        for (const auto &rect : repair.rects) {
            coverage.op(SkIRect::MakeXYWH(rect.x, rect.y, rect.width, rect.height),
                        SkRegion::kUnion_Op);
        }
        coverage.op(SkIRect::MakeWH(width, height), SkRegion::kIntersect_Op);
    }
    std::vector<std::size_t> opacity_prefix(commands.size() + 1);
    for (std::size_t i = 0; i < commands.size(); ++i) {
        opacity_prefix[i + 1] =
            opacity_prefix[i] + std::holds_alternative<contracts::PushOpacity>(*commands[i]);
    }
    auto boundaries = Boundaries(view, opacity_prefix);
    std::vector<PaintLayerCandidate> result;
    std::vector<State> stack;
    State state;
    std::size_t work{};
    std::size_t selected_end{};
    for (std::size_t i = 0; i < commands.size(); ++i) {
        const auto *command = commands[i];
        if (auto found = boundaries.find(i); found != boundaries.end() && i >= selected_end) {
            auto candidate = std::move(found->second);
            ++stats.candidates;
            const auto body = commands.subspan(i + 1, candidate.last - i - 1);
            std::optional<SkRect> boundary_hint = hints[opacity_prefix[i]];
            if (candidate.explicit_opaque_boundary && candidate.instance->content &&
                candidate.instance->content->local_ink) {
                const auto &ink = *candidate.instance->content->local_ink;
                boundary_hint = SkRect::MakeXYWH(
                    static_cast<SkScalar>(ink.x), static_cast<SkScalar>(ink.y),
                    static_cast<SkScalar>(ink.width), static_cast<SkScalar>(ink.height));
            }

            if (!state.visible || state.isolation || !IntegerTranslation(state.matrix) ||
                !FullInk(body, resources, candidate, work) ||
                !RasterOrigin(state, boundary_hint, coverage, candidate) ||
                (candidate.draws < options.minimum_draws &&
                 candidate.glyphs < options.minimum_glyphs)) {
                ++stats.policy_bypasses;
            } else {
                selected_end = candidate.last + 1;
                result.push_back(std::move(candidate));
            }
        }
        if (Push(*command)) {
            stack.push_back(state);
            Apply(*command, state);
        } else if (Pop(*command)) {
            state = stack.back();
            stack.pop_back();
        }
    }
    return result;
}
} // namespace prism::render_skia::detail
