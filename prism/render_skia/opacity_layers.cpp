#include "opacity_layers_p.hpp"
#include "prism/contracts/paint_content.hpp"
#include "render_geometry_p.hpp"
#include "resource_table_p.hpp"
#include <algorithm>
#include <cstddef>
#include <limits>
#include <utility>
#include <variant>

namespace prism::render_skia::detail {
namespace {
struct Layer {
    SkMatrix prefix;
    SkMatrix parent_transform;
    SkMatrix relative{SkMatrix::I()};
    SkRect local_ink{SkRect::MakeEmpty()};
    bool known{true};
};

struct TransformFrame {
    SkMatrix global;
    SkMatrix relative;
    std::size_t layer;
};

constexpr auto kNoLayer = std::numeric_limits<std::size_t>::max();
constexpr SkScalar kDeviceGuard = 2;
constexpr unsigned kGuardAttempts = 12;

bool NeedsLayer(const contracts::DrawCommand &command)
{
    const auto *opacity = std::get_if<contracts::PushOpacity>(&command);
    return opacity && opacity->opacity > 0 && opacity->opacity < 1;
}

bool IsClip(const contracts::DrawCommand &command)
{
    return std::holds_alternative<contracts::PushClipRect>(command) ||
           std::holds_alternative<contracts::PushClipRoundedRect>(command) ||
           std::holds_alternative<contracts::PushClipContour>(command) ||
           std::holds_alternative<contracts::PopClip>(command);
}

bool ResourcesKnown(const contracts::DrawCommand &command, const ResourceTable &resources)
{
    if (const auto *image = std::get_if<contracts::DrawImage>(&command)) {
        return resources.HasImage(image->image);
    }
    if (const auto *glyphs = std::get_if<contracts::DrawGlyphRun>(&command)) {
        return resources.HasFont(glyphs->font);
    }
    return true;
}

bool HasOuterBlur(const contracts::DrawCommand &command)
{
    if (const auto *shadow = std::get_if<contracts::RoundedRectShadow>(&command)) {
        return !shadow->inset && shadow->blur > 0;
    }
    if (const auto *shadow = std::get_if<contracts::ContourShadow>(&command)) {
        return !shadow->inset && shadow->blur > 0;
    }
    return false;
}

bool InvertFinite(const SkMatrix &matrix, SkMatrix *inverse)
{
    return matrix.isFinite() && matrix.invert(inverse) && inverse->isFinite();
}

std::optional<SkRect> GuardedHint(const Layer &layer)
{
    SkMatrix inverse;
    if (!layer.known || !InvertFinite(layer.prefix, &inverse)) {
        return std::nullopt;
    }
    if (layer.local_ink.isEmpty()) {
        return layer.local_ink;
    }

    SkRect device_ink;
    if (!MapDeviceBounds(layer.prefix, layer.local_ink, &device_ink)) {
        return std::nullopt;
    }
    const auto guarded_device = device_ink.makeOutset(kDeviceGuard, kDeviceGuard);
    if (!guarded_device.isFinite()) {
        return std::nullopt;
    }

    if (!layer.prefix.hasPerspective()) {
        SkRect local;
        if (!MapDeviceBounds(inverse, guarded_device, &local)) {
            return std::nullopt;
        }
        local.join(layer.local_ink);
        return local;
    }

    // Bounds are supplied in the group's entry coordinate space. Expand there
    // until their projection also contains device AA/hinted glyph margins.
    // A fixed local outset would lose those pixels under a small outer scale.
    auto padding = kDeviceGuard;
    for (unsigned attempt = 0; attempt < kGuardAttempts; ++attempt) {
        const auto local = layer.local_ink.makeOutset(padding, padding);
        SkRect projected;
        if (!MapDeviceBounds(layer.prefix, local, &projected)) {
            // Includes a nonpositive/near-zero projective w at any corner.
            return std::nullopt;
        }
        if (projected.contains(guarded_device)) {
            return local;
        }
        padding *= 2;
    }
    return std::nullopt;
}

class HintTraversal {
public:
    HintTraversal(const ResourceTable &resources, const SkMatrix &prefix)
        : resources_(resources), matrix_(prefix)
    {
    }

    void PushTransform(const SkMatrix &transform)
    {
        const auto current = active_.empty() ? kNoLayer : active_.back();
        const auto relative = current == kNoLayer ? SkMatrix::I() : layers_[current].relative;
        transforms_.push_back({matrix_, relative, current});
        matrix_ = SkMatrix::Concat(matrix_, transform);
        if (current != kNoLayer) {
            layers_[current].relative = SkMatrix::Concat(relative, transform);
        }
    }

    void PopTransform()
    {
        const auto &frame = transforms_.back();
        matrix_ = frame.global;
        if (frame.layer != kNoLayer) {
            layers_[frame.layer].relative = frame.relative;
        }
        transforms_.pop_back();
    }

    void PushOpacity()
    {
        const auto parent = active_.empty() ? SkMatrix::I() : layers_[active_.back()].relative;
        active_.push_back(layers_.size());
        layers_.push_back({matrix_, parent});
        hints_.emplace_back();
    }

    void PopOpacity()
    {
        const auto index = active_.back();
        active_.pop_back();
        const auto &layer = layers_[index];
        hints_[index] = GuardedHint(layer);
        if (active_.empty()) {
            return;
        }

        auto &parent = layers_[active_.back()];
        SkRect ink;
        if (!hints_[index] || !MapDeviceBounds(layer.parent_transform, *hints_[index], &ink)) {
            parent.known = false;
            return;
        }
        parent.local_ink.join(ink);
    }

    void AddInk(const contracts::DrawCommand &command)
    {
        if (active_.empty()) {
            return;
        }

        auto &layer = layers_[active_.back()];
        SkMatrix inverse;
        SkRect ink;
        if (!layer.known || !ResourcesKnown(command, resources_) ||
            !InvertFinite(layer.relative, &inverse) ||
            !DeviceInkBounds(command, resources_, layer.relative, &ink)) {
            layer.known = false;
            return;
        }
        if (ink.isEmpty()) {
            return;
        }

        if (HasOuterBlur(command)) {
            // A radial blur under an outer nonuniform scale can extend farther
            // than the transformed local sigma. Preserve the existing device
            // bound for affine prefixes; perspective sigma stays unsupported.
            SkRect device;
            if (layer.prefix.hasPerspective() || !InvertFinite(layer.prefix, &inverse) ||
                !DeviceInkBounds(command, resources_, matrix_, &device) ||
                !MapDeviceBounds(inverse, device, &ink)) {
                layer.known = false;
                return;
            }
        }

        layer.local_ink.join(ink);
    }

    std::vector<std::optional<SkRect>> TakeHints()
    {
        return std::move(hints_);
    }

private:
    const ResourceTable &resources_;
    std::vector<Layer> layers_;
    std::vector<std::size_t> active_;
    std::vector<TransformFrame> transforms_;
    std::vector<std::optional<SkRect>> hints_;
    SkMatrix matrix_{SkMatrix::I()};
};
} // namespace

std::vector<std::optional<SkRect>> OpacityLayerHints(const contracts::DisplayList &list,
                                                     const ResourceTable &resources)
{
    const contracts::PaintCommandView commands(list);
    return OpacityLayerHints(commands.Commands(), resources, SkMatrix::I());
}

std::vector<std::optional<SkRect>>
OpacityLayerHints(std::span<const contracts::DrawCommand *const> commands,
                  const ResourceTable &resources, const SkMatrix &prefix)
{
    if (std::none_of(commands.begin(), commands.end(),
                     [](const auto *command) { return NeedsLayer(*command); })) {
        return {};
    }

    HintTraversal traversal(resources, prefix);
    for (const auto *entry : commands) {
        const auto &command = *entry;
        if (const auto *transform = std::get_if<contracts::PushTransform>(&command)) {
            traversal.PushTransform(TransformMatrix(*transform));
        } else if (const auto *transform =
                       std::get_if<contracts::PushProjectiveTransform>(&command)) {
            traversal.PushTransform(TransformMatrix(*transform));
        } else if (std::holds_alternative<contracts::PopTransform>(command)) {
            traversal.PopTransform();
        } else if (std::holds_alternative<contracts::PushOpacity>(command)) {
            traversal.PushOpacity();
        } else if (std::holds_alternative<contracts::PopOpacity>(command)) {
            traversal.PopOpacity();
        } else if (!IsClip(command)) {
            traversal.AddInk(command);
        }
    }
    return traversal.TakeHints();
}
} // namespace prism::render_skia::detail
