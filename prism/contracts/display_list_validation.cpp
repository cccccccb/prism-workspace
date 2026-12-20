#include "prism/contracts/display_list_validation.hpp"
#include "prism/contracts/paint_content.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

namespace prism::contracts {
namespace {
bool ValidRect(LogicalRect rect)
{
    return std::isfinite(rect.x) && std::isfinite(rect.y) && std::isfinite(rect.width) &&
           std::isfinite(rect.height) && rect.width >= 0 && rect.height >= 0 &&
           std::abs(rect.x) <= 1e6 && std::abs(rect.y) <= 1e6 && rect.width <= 1e6 &&
           rect.height <= 1e6;
}

void Check(bool valid, std::size_t index, const char *detail)
{
    if (!valid) {
        throw std::invalid_argument("DisplayList command " + std::to_string(index) + ": " + detail);
    }
}
} // namespace

void ValidateDisplayList(const DisplayList &list)
{
    if (!list.window) {
        throw std::invalid_argument("DisplayList window must be nonzero");
    }
    ValidatePaintCommands(list.commands);
}

void ValidatePaintCommands(std::span<const DrawCommand> commands)
{
    const PaintCommandView view(commands);
    ValidatePaintCommands(view);
}

struct PaintValidationWork::Impl {
    enum class Scope { Clip, Transform, Opacity };
    const PaintCommandView &view;
    std::unordered_map<std::size_t, std::size_t> prepared;
    std::vector<Scope> stack;
    std::size_t instance{}, index{}, glyph{}, completed{};
    const DrawGlyphRun *run{};
    bool ready{}, failed{};

    explicit Impl(const PaintCommandView &value) : view(value)
    {
    }

    void Step()
    {
        if (instance < view.Instances().size()) {
            const auto &range = view.Instances()[instance++];
            if (range.content_begin < range.content_end &&
                range.instance->content->PreparedView()) {
                auto &end = prepared[range.content_begin];
                end = std::max(end, range.content_end);
            }
            return;
        }
        if (run) {
            if (glyph < run->glyphs.size()) {
                const auto &value = run->glyphs[glyph++];
                Check(value.glyph_index <= UINT16_MAX && std::isfinite(value.origin.x) &&
                          std::isfinite(value.origin.y),
                      index, "invalid glyph index/origin");
            } else {
                run = nullptr;
                ++index;
            }
            return;
        }
        const auto expanded = view.Commands();
        if (index == expanded.size()) {
            if (!stack.empty()) {
                throw std::invalid_argument(
                    "DisplayList has an unclosed clip/transform/opacity stack");
            }
            ready = true;
            return;
        }
        if (const auto found = prepared.find(index); found != prepared.end()) {
            index = found->second;
            return;
        }
        const auto &command = *expanded[index];
        if (const auto *rect = std::get_if<FillRect>(&command)) {
            Check(ValidRect(rect->bounds), index, "invalid rectangle bounds");
            if (rect->gradient) {
                ValidateGradient(*rect->gradient);
            }
        } else if (const auto *rect = std::get_if<FillRoundedRect>(&command)) {
            Check(ValidRect(rect->bounds) && std::isfinite(rect->radius) && rect->radius >= 0,
                  index, "invalid rounded rectangle bounds/radius");
            if (rect->gradient) {
                ValidateGradient(*rect->gradient);
            }
        } else if (const auto *rect = std::get_if<StrokeRoundedRect>(&command)) {
            Check(ValidRect(rect->bounds) && std::isfinite(rect->radius) && rect->radius >= 0 &&
                      std::isfinite(rect->width) && rect->width >= 0 && rect->width <= 512,
                  index, "invalid rounded stroke bounds/radius/width");
            if (rect->gradient) {
                ValidateGradient(*rect->gradient);
            }
        } else if (const auto *shadow = std::get_if<RoundedRectShadow>(&command)) {
            Check(ValidRect(shadow->bounds) && std::isfinite(shadow->radius) &&
                      shadow->radius >= 0 && std::isfinite(shadow->blur) && shadow->blur >= 0 &&
                      shadow->blur <= 512 && std::isfinite(shadow->offset_y) &&
                      std::abs(shadow->offset_y) <= 16384 && std::isfinite(shadow->offset_x) &&
                      std::abs(shadow->offset_x) <= 16384 && std::isfinite(shadow->spread) &&
                      std::abs(shadow->spread) <= 256 && shadow->style <= ShadowStyle::Outer,
                  index, "invalid shadow bounds/radius/blur/offset/spread");
            if (shadow->gradient) {
                ValidateGradient(*shadow->gradient);
            }
        } else if (const auto *fill = std::get_if<FillContour>(&command)) {
            ValidateContour(fill->contour);
            if (fill->gradient) {
                ValidateGradient(*fill->gradient);
            }
        } else if (const auto *stroke = std::get_if<StrokeContour>(&command)) {
            ValidateContour(stroke->contour);
            Check(std::isfinite(stroke->width) && stroke->width >= 0 && stroke->width <= 512, index,
                  "invalid contour stroke width");
            if (stroke->gradient) {
                ValidateGradient(*stroke->gradient);
            }
        } else if (const auto *shadow = std::get_if<ContourShadow>(&command)) {
            ValidateContour(shadow->contour);
            Check(std::isfinite(shadow->blur) && shadow->blur >= 0 && shadow->blur <= 512 &&
                      std::isfinite(shadow->offset_y) && std::abs(shadow->offset_y) <= 16384 &&
                      std::isfinite(shadow->offset_x) && std::abs(shadow->offset_x) <= 16384 &&
                      std::isfinite(shadow->spread) && std::abs(shadow->spread) <= 256 &&
                      shadow->style <= ShadowStyle::Outer,
                  index, "invalid contour shadow blur/offset/spread");
            if (shadow->gradient) {
                ValidateGradient(*shadow->gradient);
            }
        } else if (const auto *icon = std::get_if<DrawIcon>(&command)) {
            Check(ValidRect(icon->bounds) && !icon->name.empty() && icon->name.size() <= 256 &&
                      icon->icon_theme.size() <= 64,
                  index, "invalid icon bounds/name");
        } else if (const auto *image = std::get_if<DrawImage>(&command)) {
            Check(ValidRect(image->destination) && image->fit >= ImageFit::Fill &&
                      image->fit <= ImageFit::Cover,
                  index, "invalid image destination/fit");
        } else if (const auto *run = std::get_if<DrawGlyphRun>(&command)) {
            Check(run->glyphs.size() <= 100000 && std::isfinite(run->font_size) &&
                      run->font_size > 0 && run->font_size <= 512,
                  index, "invalid glyph count/font size");
            this->run = run;
            glyph = 0;
            return;
        } else if (const auto *clip = std::get_if<PushClipRect>(&command)) {
            Check(ValidRect(clip->bounds) && stack.size() < 256, index,
                  "invalid rectangle clip bounds/depth");
            stack.push_back(Scope::Clip);
        } else if (const auto *clip = std::get_if<PushClipRoundedRect>(&command)) {
            Check(ValidRect(clip->bounds) && std::isfinite(clip->radius) && clip->radius >= 0 &&
                      stack.size() < 256,
                  index, "invalid rounded clip bounds/radius/depth");
            stack.push_back(Scope::Clip);
        } else if (const auto *clip = std::get_if<PushClipContour>(&command)) {
            ValidateContour(clip->contour);
            Check(stack.size() < 256, index, "contour clip depth exceeds 256");
            stack.push_back(Scope::Clip);
        } else if (const auto *transform = std::get_if<PushTransform>(&command)) {
            Check(stack.size() < 256, index, "transform stack depth exceeds 256");
            for (double value : transform->values) {
                Check(std::isfinite(value) && std::abs(value) <= 1e6, index,
                      "invalid affine transform value");
            }
            stack.push_back(Scope::Transform);
        } else if (const auto *transform = std::get_if<PushProjectiveTransform>(&command)) {
            Check(stack.size() < 256 && InvertProjectiveTransform(transform->matrix).has_value(),
                  index, "invalid projective transform/depth");
            stack.push_back(Scope::Transform);
        } else if (const auto *opacity = std::get_if<PushOpacity>(&command)) {
            Check(stack.size() < 256 && std::isfinite(opacity->opacity) && opacity->opacity >= 0 &&
                      opacity->opacity <= 1,
                  index, "invalid group opacity/depth");
            stack.push_back(Scope::Opacity);
        } else if (std::holds_alternative<PopClip>(command)) {
            Check(!stack.empty() && stack.back() == Scope::Clip, index,
                  "clip pop does not match push");
            stack.pop_back();
        } else if (std::holds_alternative<PopTransform>(command)) {
            Check(!stack.empty() && stack.back() == Scope::Transform, index,
                  "transform pop does not match push");
            stack.pop_back();
        } else if (std::holds_alternative<PopOpacity>(command)) {
            Check(!stack.empty() && stack.back() == Scope::Opacity, index,
                  "opacity pop does not match push");
            stack.pop_back();
        }
        ++index;
    }
};

PaintValidationWork::PaintValidationWork(const PaintCommandView &view)
    : impl_(std::make_unique<Impl>(view))
{
}

PaintValidationWork::~PaintValidationWork() = default;

bool PaintValidationWork::Ready() const noexcept
{
    return impl_->ready;
}

std::size_t PaintValidationWork::CompletedWork() const noexcept
{
    return impl_->completed;
}

bool PaintValidationWork::Advance(std::size_t max_work,
                                  std::chrono::steady_clock::time_point deadline)
{
    if (impl_->failed) {
        throw std::logic_error("Failed paint validation cannot resume");
    }
    try {
        const bool unbounded = deadline == std::chrono::steady_clock::time_point::max();
        while (!Ready() && max_work && (unbounded || std::chrono::steady_clock::now() < deadline)) {
            impl_->Step();
            ++impl_->completed;
            --max_work;
        }
    } catch (...) {
        impl_->failed = true;
        throw;
    }
    return Ready();
}

void ValidatePaintCommands(const PaintCommandView &view)
{
    PaintValidationWork work(view);
    work.Advance(std::numeric_limits<std::size_t>::max(),
                 std::chrono::steady_clock::time_point::max());
}
} // namespace prism::contracts
