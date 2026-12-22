#include "prism/render_skia/raster_renderer.hpp"
#include "image_provider_p.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkRegion.h"
#include "include/core/SkSurface.h"
#include "opacity_layers_p.hpp"
#include "paint_replay_p.hpp"
#include "prepared_paint_p.hpp"
#include "prism/contracts/display_list_validation.hpp"
#include "prism/contracts/paint_content.hpp"
#include "render_geometry_p.hpp"
#include "resource_table_p.hpp"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <variant>
#include <vector>

namespace prism::render_skia {

struct RasterRenderer::Impl {
    detail::ResourceTable resources;
};

namespace {
bool Validate(const contracts::DisplayList &list, const detail::ResourceTable &resources)
{
    try {
        contracts::ValidateDisplayList(list);
    } catch (const std::invalid_argument &) {
        return false;
    }

    const contracts::PaintCommandView commands(list);
    for (const auto *entry : commands.Commands()) {
        const auto &command = *entry;
        if (const auto *image = std::get_if<contracts::DrawImage>(&command)) {
            if (!image->image || !resources.HasImage(image->image)) {
                return false;
            }
        } else if (const auto *run = std::get_if<contracts::DrawGlyphRun>(&command)) {
            if (!run->font || !resources.HasFont(run->font)) {
                return false;
            }
        }
    }
    return true;
}

} // namespace

RasterRenderer::RasterRenderer(std::string font_path) : impl_(std::make_unique<Impl>())
{
    if (!font_path.empty()) {
        RegisterFont(default_font_, font_path);
    }
}

RasterRenderer::~RasterRenderer() = default;

bool RasterRenderer::Ready() const
{
    return impl_->resources.HasAnyFont();
}

bool RasterRenderer::RegisterFont(contracts::ResourceId id, const std::string &path, int face_index)
{
    return impl_->resources.RegisterFont(id, path, face_index);
}

bool RasterRenderer::RegisterImage(contracts::ResourceId id, const runtime::DecodedImage &image)
{
    return impl_->resources.RegisterImage(id, image);
}

bool RasterRenderer::RegisterImage(contracts::ResourceId id, runtime::ImageLease image)
{
    return impl_->resources.RegisterImage(id, std::move(image));
}

void RasterRenderer::UnregisterImage(contracts::ResourceId id)
{
    impl_->resources.UnregisterImage(id);
}

std::uint64_t RasterRenderer::ResourceEpoch() const
{
    return impl_->resources.ResourceEpoch();
}

std::optional<contracts::DamageRegion>
RasterRenderer::ClipRepair(const contracts::DamageRegion &repair, int width, int height)
{
    if (width <= 0 || height <= 0 || width > 4096 || height > 4096) {
        return std::nullopt;
    }
    if (repair.full) {
        return contracts::DamageRegion::Full();
    }
    SkRegion union_region;
    for (const auto &rect : repair.rects) {
        if (rect.width < 0 || rect.height < 0) {
            return std::nullopt;
        }
        const auto left = std::clamp<std::int64_t>(rect.x, 0, width);
        const auto top = std::clamp<std::int64_t>(rect.y, 0, height);
        const auto right = std::clamp<std::int64_t>(std::int64_t(rect.x) + rect.width, 0, width);
        const auto bottom = std::clamp<std::int64_t>(std::int64_t(rect.y) + rect.height, 0, height);
        if (right <= left || bottom <= top) {
            continue;
        }
        union_region.op(SkIRect::MakeLTRB(static_cast<int>(left), static_cast<int>(top),
                                          static_cast<int>(right), static_cast<int>(bottom)),
                        SkRegion::kUnion_Op);
    }
    // Full is legal only when the declared union itself covers the target.
    if (union_region.contains(SkIRect::MakeWH(width, height))) {
        return contracts::DamageRegion::Full();
    }
    contracts::DamageRegion result;
    for (SkRegion::Iterator it(union_region); !it.done(); it.next()) {
        const auto &rect = it.rect();
        result.rects.push_back({rect.x(), rect.y(), rect.width(), rect.height()});
    }
    return result;
}

contracts::DamageRegion RasterRenderer::CompareDamage(const contracts::DisplayList *previous,
                                                      const contracts::DisplayList &next, int width,
                                                      int height,
                                                      std::uint64_t previous_resource_epoch) const
{
    if (!Ready() || width <= 0 || height <= 0 || width > 4096 || height > 4096 || !previous ||
        previous_resource_epoch != ResourceEpoch() || previous->window != next.window ||
        !Validate(*previous, impl_->resources) || !Validate(next, impl_->resources)) {
        return contracts::DamageRegion::Full();
    }
    return detail::CompareDisplayListDamage(*previous, next, width, height, impl_->resources);
}

bool RasterRenderer::Render(const contracts::DisplayList &list, void *pixels, int width, int height,
                            int stride) const
{
    return Render(list, pixels, width, height, stride, contracts::DamageRegion::Full());
}

bool RasterRenderer::Render(const contracts::DisplayList &list, void *pixels, int width, int height,
                            int stride, const contracts::DamageRegion &repair) const
{
    if (!pixels || width <= 0 || height <= 0 || width > 4096 || height > 4096 ||
        stride < width * 4) {
        return false;
    }
    const auto clipped = ClipRepair(repair, width, height);
    if (!clipped) {
        return false;
    }
    if (!clipped->full) {
        // Raster scan conversion may clip curves before computing AA coverage,
        // changing a few rounding bits compared with an unclipped full replay.
        // This diagnostic backend conservatively rasterizes the complete list
        // into scratch, then changes only the exactly declared repair spans.
        // Ganesh calls Replay directly and retains its actual partial drawing.
        if (clipped->rects.empty()) {
            return Ready() && Validate(list, impl_->resources);
        }
        std::vector<std::uint8_t> scratch(static_cast<std::size_t>(width) * height * 4);
        if (!Render(list, scratch.data(), width, height, width * 4)) {
            return false;
        }
        auto *destination = static_cast<std::uint8_t *>(pixels);
        for (const auto &rect : clipped->rects) {
            const auto span_bytes = static_cast<std::size_t>(rect.width) * 4;
            for (int y = rect.y; y < rect.y + rect.height; ++y) {
                const auto x_bytes = static_cast<std::size_t>(rect.x) * 4;
                std::memcpy(destination + static_cast<std::size_t>(y) * stride + x_bytes,
                            scratch.data() + static_cast<std::size_t>(y) * width * 4 + x_bytes,
                            span_bytes);
            }
        }
        return true;
    }
    const auto info = SkImageInfo::Make(width, height, kBGRA_8888_SkColorType, kPremul_SkAlphaType);
    auto surface = SkSurfaces::WrapPixels(info, pixels, static_cast<std::size_t>(stride));
    if (!surface) {
        return false;
    }
    const auto prepared = detail::PreparePaint(list, impl_->resources);
    return prepared &&
           Replay(*prepared, surface->getCanvas(), width, height, repair, impl_->resources);
}

bool RasterRenderer::Replay(const detail::PreparedPaint &prepared, SkCanvas *canvas, int width,
                            int height, const contracts::DamageRegion &repair,
                            const detail::ResourceTable &resources,
                            const detail::ImageProvider *images, detail::PaintLayerProvider *layers)
{
    if (!resources.HasFont(contracts::ResourceId{1}) || !canvas) {
        return false;
    }
    const auto clipped = ClipRepair(repair, width, height);
    if (!clipped) {
        return false;
    }
    if (!clipped->full && clipped->rects.empty()) {
        return true;
    }
    const auto &commands = prepared.commands;
    if (images) {
        for (const auto *entry : commands.Commands()) {
            const auto &command = *entry;
            const auto *image = std::get_if<contracts::DrawImage>(&command);
            if (image && !images->Find(image->image)) {
                return false;
            }
        }
    }
    SkAutoCanvasRestore restore(canvas, true);
    if (!clipped->full) {
        SkRegion region;
        for (const auto &rect : clipped->rects) {
            region.op(SkIRect::MakeXYWH(rect.x, rect.y, rect.width, rect.height),
                      SkRegion::kUnion_Op);
        }
        canvas->clipRegion(region, SkClipOp::kIntersect);
    }
    // Src replacement erases old translucent pixels only in the repair clip.
    canvas->drawColor(SK_ColorTRANSPARENT, SkBlendMode::kSrc);
    detail::ReplayPaintCommands(commands.Commands(), *canvas, prepared.opacity_hints, resources,
                                images, prepared.text, layers, prepared.ranges, *clipped);
    return true;
}

} // namespace prism::render_skia
