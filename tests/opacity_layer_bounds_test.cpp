#include "opacity_layers_p.hpp"
#include "prepared_paint_p.hpp"
#include "prism/render_skia/raster_renderer.hpp"
#include "resource_table_p.hpp"

#include "include/core/SkBlurTypes.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkFont.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkMaskFilter.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRRect.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkSurface.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace prism::contracts;
using prism::render_skia::RasterRenderer;
using prism::render_skia::detail::OpacityLayerHints;
using prism::render_skia::detail::ResourceTable;
using Pixels = std::vector<std::uint32_t>;
constexpr int width = 180;
constexpr int height = 140;
constexpr ResourceId image_id{2};
constexpr Color red{228, 69, 83, 255};
constexpr Color blue{60, 124, 221, 255};
constexpr ProjectiveTransform perspective{{1, .04, 22, .02, .94, 16, .0012, .0008, 1}};
constexpr ProjectiveTransform inner_perspective{{1, .03, 6, 0, 1, 4, .0006, .0003, 1}};

void Require(bool condition, const std::string &message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

SkMatrix Matrix(const ProjectiveTransform &value)
{
    const auto &m = value.values;
    SkMatrix result;
    result.setAll(m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8]);
    return result;
}

SkPaint Paint(Color color)
{
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setColor(SkColorSetARGB(color.a, color.r, color.g, color.b));
    return paint;
}

void RoundRect(SkCanvas *canvas, float x, float y, float w, float h, float radius, Color color)
{
    SkRRect shape;
    shape.setRectXY(SkRect::MakeXYWH(x, y, w, h), radius, radius);
    canvas->drawRRect(shape, Paint(color));
}

DisplayList List(std::vector<DrawCommand> commands)
{
    return {{1}, 1, std::move(commands)};
}

struct Fixture {
    explicit Fixture(const std::string &path) : renderer(path)
    {
        Require(renderer.Ready(), "Renderer font failed: " + path);
        Require(resources.RegisterFont({1}, path), "Reference font failed: " + path);

        prism::runtime::DecodedImage image;
        image.width = 2;
        image.height = 2;
        image.rgba = {255, 20, 20, 255, 20, 255, 20, 150, 20, 20, 255, 190, 255, 255, 255, 255};
        Require(resources.RegisterImage(image_id, image) && renderer.RegisterImage(image_id, image),
                "Generated image registration failed");

        SkFont font(resources.Font({1}), 21);
        glyphs = {font.unicharToGlyph('P'), font.unicharToGlyph('r'), font.unicharToGlyph('i')};
        Require(
            std::all_of(glyphs.begin(), glyphs.end(), [](SkGlyphID glyph) { return glyph != 0; }),
            "Expected glyphs absent from supplied font");
    }

    RasterRenderer renderer;
    ResourceTable resources;
    std::array<SkGlyphID, 3> glyphs;
    std::array<SkPoint, 3> origins{{{16.25f, 34.5f}, {30.75f, 34.5f}, {40.25f, 34.5f}}};
};

void Before(SkCanvas *canvas)
{
    canvas->drawRect(SkRect::MakeXYWH(3, 3, 9, 9), Paint({50, 190, 90, 255}));
}

void After(SkCanvas *canvas)
{
    canvas->drawRect(SkRect::MakeXYWH(166, 126, 9, 9), Paint({230, 170, 45, 255}));
}

DisplayList WithExternalMarkers(DisplayList list)
{
    list.commands.insert(list.commands.begin(), FillRect{{3, 3, 9, 9}, {50, 190, 90, 255}});
    list.commands.emplace_back(FillRect{{166, 126, 9, 9}, {230, 170, 45, 255}});
    return list;
}

using ReferencePainter = void (*)(SkCanvas *, const Fixture &);

Pixels Reference(const Fixture &fixture, ReferencePainter painter)
{
    Pixels result(width * height);
    const auto info = SkImageInfo::Make(width, height, kBGRA_8888_SkColorType, kPremul_SkAlphaType);
    auto surface = SkSurfaces::WrapPixels(info, result.data(), width * 4);
    Require(static_cast<bool>(surface), "Reference surface allocation failed");

    auto *canvas = surface->getCanvas();
    canvas->clear(SK_ColorTRANSPARENT);
    Before(canvas);
    painter(canvas, fixture);
    After(canvas);
    return result;
}

bool Contains(const DamageRegion &repair, int x, int y)
{
    return repair.full ||
           std::any_of(repair.rects.begin(), repair.rects.end(), [x, y](const auto &r) {
               return x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
           });
}

void Compare(const Pixels &actual, const Pixels &expected, const std::string &name)
{
    for (std::size_t i = 0; i < actual.size(); ++i) {
        for (unsigned shift : {0U, 8U, 16U, 24U}) {
            const int a = (actual[i] >> shift) & 255;
            const int e = (expected[i] >> shift) & 255;
            Require(std::abs(a - e) <= 1, name + " differs at " + std::to_string(i % width) + "," +
                                              std::to_string(i / width) + " channel " +
                                              std::to_string(shift) + ": " + std::to_string(a) +
                                              " vs " + std::to_string(e));
        }
        Require((expected[i] >> 24) <= 1 || (actual[i] >> 24) != 0,
                name + " clipped a visible reference edge");
    }
}

void CheckPixels(Fixture &fixture, const DisplayList &content, ReferencePainter painter,
                 const std::string &name)
{
    const auto list = WithExternalMarkers(content);
    const auto expected = Reference(fixture, painter);
    Pixels actual(width * height);
    Require(fixture.renderer.Render(list, actual.data(), width, height, width * 4),
            name + " full render rejected");
    Compare(actual, expected, name + " full");

    const DamageRegion repair{false, {{11, 13, 63, 82}, {82, 21, 65, 73}}};
    constexpr std::uint32_t untouched = 0x60402010;
    actual.assign(width * height, untouched);
    Pixels partial(width * height, untouched);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            if (Contains(repair, x, y)) {
                partial[y * width + x] = expected[y * width + x];
            }
        }
    }
    Require(fixture.renderer.Render(list, actual.data(), width, height, width * 4, repair),
            name + " partial render rejected");
    Compare(actual, partial, name + " partial");
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            Require(Contains(repair, x, y) || actual[y * width + x] == untouched,
                    name + " wrote outside declared repair");
        }
    }
}

DisplayList OuterList()
{
    return List({PushProjectiveTransform{perspective}, PushOpacity{.61},
                 FillRect{{10.25, 8.25, 48.5, 35.5}, red},
                 FillRoundedRect{{39.25, 25.25, 40, 33}, 7, blue}, PopOpacity{}, PopTransform{}});
}

void OuterReference(SkCanvas *canvas, const Fixture &)
{
    canvas->save();
    canvas->concat(Matrix(perspective));
    canvas->saveLayerAlphaf(nullptr, .61f);
    canvas->drawRect(SkRect::MakeXYWH(10.25f, 8.25f, 48.5f, 35.5f), Paint(red));
    RoundRect(canvas, 39.25f, 25.25f, 40, 33, 7, blue);
    canvas->restore();
    canvas->restore();
}

void CheckOuterPerspective(Fixture &fixture)
{
    const auto list = OuterList();
    const auto hints = OpacityLayerHints(WithExternalMarkers(list), fixture.resources);
    Require(hints.size() == 1 && hints[0], "Safe outer perspective requires a local hint");
    Require(hints[0]->contains(SkRect::MakeLTRB(10.25f, 8.25f, 79.25f, 58.25f)),
            "Perspective hint excludes local body ink");
    Require(hints[0]->width() < 96 && hints[0]->height() < 80 && hints[0]->left() > 0 &&
                hints[0]->top() > 0,
            "Outer perspective widened a small body to external/full-window content");
    Require(hints[0]->left() < 10.25f && hints[0]->right() > 79.25f,
            "Fractional antialias edges require outsets");
    CheckPixels(fixture, list, OuterReference, "outer perspective");
}

DisplayList NestedList()
{
    return List({PushProjectiveTransform{perspective}, PushOpacity{.72},
                 FillRect{{14, 12, 64, 44}, red}, PushTransform{{1.1, .15, 20, .05, .9, 7}},
                 PushOpacity{.48}, PushProjectiveTransform{inner_perspective},
                 FillRoundedRect{{4.5, 5.25, 28, 24}, 5, blue}, PopTransform{}, PopOpacity{},
                 PopTransform{}, FillRect{{9, 61, 15, 9}, blue}, PopOpacity{}, PopTransform{}});
}

void NestedReference(SkCanvas *canvas, const Fixture &)
{
    canvas->save();
    canvas->concat(Matrix(perspective));
    canvas->saveLayerAlphaf(nullptr, .72f);
    canvas->drawRect(SkRect::MakeXYWH(14, 12, 64, 44), Paint(red));
    canvas->save();
    SkMatrix affine;
    affine.setAll(1.1f, .15f, 20, .05f, .9f, 7, 0, 0, 1);
    canvas->concat(affine);
    canvas->saveLayerAlphaf(nullptr, .48f);
    canvas->concat(Matrix(inner_perspective));
    RoundRect(canvas, 4.5f, 5.25f, 28, 24, 5, blue);
    canvas->restore();
    canvas->restore();
    canvas->drawRect(SkRect::MakeXYWH(9, 61, 15, 9), Paint(blue));
    canvas->restore();
    canvas->restore();
}

void CheckNested(Fixture &fixture)
{
    const auto list = NestedList();
    const auto hints = OpacityLayerHints(list, fixture.resources);
    Require(hints.size() == 2 && hints[0] && hints[1], "Nested safe groups need two local hints");
    Require(hints[0]->contains(SkRect::MakeXYWH(9, 61, 15, 9)),
            "Inner transform leaked after restore into the parent bounds");
    Require(hints[0]->width() < 110 && hints[1]->width() < 65,
            "Nested hint accidentally uses global/device coordinates");
    CheckPixels(fixture, list, NestedReference, "nested transforms and opacity");
}

void ClipReference(SkCanvas *canvas, const Fixture &)
{
    canvas->save();
    canvas->clipRect(SkRect::MakeXYWH(13, 12, 98, 85));
    canvas->concat(Matrix(perspective));
    canvas->saveLayerAlphaf(nullptr, .55f);
    RoundRect(canvas, 2.5f, 5.5f, 75, 60, 9, blue);
    canvas->drawRect(SkRect::MakeXYWH(125, 10, 20, 25), Paint(red));
    canvas->restore();
    canvas->restore();
}

void CheckClip(Fixture &fixture)
{
    const auto list =
        List({PushClipRect{{13, 12, 98, 85}}, PushProjectiveTransform{perspective},
              PushOpacity{.55}, FillRoundedRect{{2.5, 5.5, 75, 60}, 9, blue},
              FillRect{{125, 10, 20, 25}, red}, PopOpacity{}, PopTransform{}, PopClip{}});
    const auto hints = OpacityLayerHints(list, fixture.resources);
    Require(hints.size() == 1 && hints[0] && hints[0]->right() >= 145,
            "A clip must not erase conservative ink needed by the group");
    CheckPixels(fixture, list, ClipReference, "clip and external content");
}

void DownscaleReference(SkCanvas *canvas, const Fixture &)
{
    canvas->save();
    canvas->translate(20, 20);
    canvas->scale(.125f, .2f);
    canvas->saveLayerAlphaf(nullptr, .57f);
    RoundRect(canvas, 64.25f, 96.25f, 240, 180, 17, red);
    canvas->restore();
    canvas->restore();
}

void CheckDownscale(Fixture &fixture)
{
    const auto list =
        List({PushTransform{{.125, 0, 20, 0, .2, 20}}, PushOpacity{.57},
              FillRoundedRect{{64.25, 96.25, 240, 180}, 17, red}, PopOpacity{}, PopTransform{}});
    const auto hints = OpacityLayerHints(list, fixture.resources);
    Require(hints.size() == 1 && hints[0], "Finite downscale needs a conservative hint");
    SkMatrix prefix;
    prefix.setAll(.125f, 0, 20, 0, .2f, 20, 0, 0, 1);
    auto projected = prefix.mapRect(*hints[0]);
    const auto required = SkRect::MakeLTRB(26.03125f, 37.25f, 60.03125f, 77.25f);
    Require(projected.contains(required), "Local outsets lost the two-device-pixel AA margin");
    CheckPixels(fixture, list, DownscaleReference, "downscale AA coverage");
}

void LargeScaleReference(SkCanvas *canvas, const Fixture &)
{
    canvas->save();
    canvas->translate(20, 20);
    canvas->scale(1000, 1000);
    canvas->saveLayerAlphaf(nullptr, .63f);
    canvas->drawRect(SkRect::MakeXYWH(.02025f, .03025f, .1005f, .0705f), Paint(blue));
    canvas->restore();
    canvas->restore();
}

void CheckLargeScale(Fixture &fixture)
{
    const auto list =
        List({PushTransform{{1000, 0, 20, 0, 1000, 20}}, PushOpacity{.63},
              FillRect{{.02025, .03025, .1005, .0705}, blue}, PopOpacity{}, PopTransform{}});
    const auto hints = OpacityLayerHints(list, fixture.resources);
    Require(hints.size() == 1 && hints[0], "Finite large affine scale needs a local hint");
    Require(hints[0]->contains(SkRect::MakeXYWH(.02025f, .03025f, .1005f, .0705f)),
            "Large affine scale excludes local body ink");
    Require(hints[0]->width() < .106f && hints[0]->height() < .076f,
            "Device AA guard became a huge fixed local margin under large scale");
    CheckPixels(fixture, list, LargeScaleReference, "large affine scale tightness");
}

void ShadowReference(SkCanvas *canvas, const Fixture &)
{
    canvas->save();
    canvas->concat(Matrix(perspective));
    canvas->saveLayerAlphaf(nullptr, .6f);
    auto shadow = Paint({0, 0, 0, 180});
    shadow.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, 3));
    SkRRect shape;
    shape.setRectXY(SkRect::MakeXYWH(30, 32, 50, 30), 8, 8);
    canvas->drawRRect(shape, shadow);
    RoundRect(canvas, 30, 28, 50, 30, 8, blue);
    canvas->restore();
    canvas->restore();
}

void CheckShadowFallback(Fixture &fixture)
{
    const auto list =
        List({PushProjectiveTransform{perspective}, PushOpacity{.6},
              RoundedRectShadow{{30, 28, 50, 30}, 8, 3, 4, {0, 0, 0, 180}, false},
              FillRoundedRect{{30, 28, 50, 30}, 8, blue}, PopOpacity{}, PopTransform{}});
    const auto hints = OpacityLayerHints(list, fixture.resources);
    Require(hints.size() == 1 && !hints[0], "Perspective blur must retain the safe unhinted path");
    CheckPixels(fixture, list, ShadowReference, "perspective shadow fallback");
}

DisplayList ResourceList(const Fixture &fixture)
{
    DrawGlyphRun glyphs{{1}, {}, red, 21};
    for (std::size_t i = 0; i < fixture.glyphs.size(); ++i) {
        glyphs.glyphs.push_back(
            {fixture.glyphs[i], {fixture.origins[i].x(), fixture.origins[i].y()}});
    }
    return List({PushProjectiveTransform{perspective}, PushOpacity{.67}, glyphs,
                 DrawImage{image_id, {18.25, 47.5, 34, 19}, ImageFit::Fill}, PopOpacity{},
                 PopTransform{}});
}

void ResourceReference(SkCanvas *canvas, const Fixture &fixture)
{
    canvas->save();
    canvas->concat(Matrix(perspective));
    canvas->saveLayerAlphaf(nullptr, .67f);
    SkFont font(fixture.resources.Font({1}), 21);
    canvas->drawGlyphs(fixture.glyphs.size(), fixture.glyphs.data(), fixture.origins.data(),
                       SkPoint::Make(0, 0), font, Paint(red));
    canvas->drawImageRect(fixture.resources.Image(image_id),
                          SkRect::MakeXYWH(18.25f, 47.5f, 34, 19),
                          SkSamplingOptions(SkFilterMode::kLinear), nullptr);
    canvas->restore();
    canvas->restore();
}

void CheckResources(Fixture &fixture)
{
    const auto list = ResourceList(fixture);
    const auto hints = OpacityLayerHints(list, fixture.resources);
    Require(hints.size() == 1 && hints[0] && hints[0]->width() < 75 && hints[0]->height() < 80,
            "Registered glyph/image content should have finite tight bounds");
    CheckPixels(fixture, list, ResourceReference, "glyph and generated image");
}

void CheckFallbacksAndIndexing(Fixture &fixture)
{
    const auto indexed = List({PushOpacity{0}, FillRect{{1, 1, 5, 5}, red}, PopOpacity{},
                               PushOpacity{1}, FillRect{{10, 10, 8, 8}, blue}, PopOpacity{},
                               PushOpacity{.5}, FillRect{{30, 30, 12, 12}, red}, PopOpacity{}});
    const auto hints = OpacityLayerHints(indexed, fixture.resources);
    Require(hints.size() == 3 && hints[2] && hints[2]->contains(SkRect::MakeXYWH(30, 30, 12, 12)),
            "Opacity zero/one entries shifted the partial-opacity hint index");
    Require(OpacityLayerHints(List({PushOpacity{0}, PopOpacity{}, PushOpacity{1}, PopOpacity{}}),
                              fixture.resources)
                .empty(),
            "Opaque/hidden-only lists must not allocate hint entries");

    const std::array<ProjectiveTransform, 3> dangerous{
        ProjectiveTransform{{0, 0, 0, 0, 1, 0, 0, 0, 1}},
        ProjectiveTransform{{1, 0, 0, 0, 1, 0, -.02, 0, 1}},
        ProjectiveTransform{{1, 0, 0, 0, 1, 0, 0, 0, .000001}}};
    for (const auto &prefix : dangerous) {
        const auto unsafe = List({PushProjectiveTransform{prefix}, PushOpacity{.5},
                                  FillRect{{30, 10, 40, 30}, red}, PopOpacity{}, PopTransform{}});
        const auto result = OpacityLayerHints(unsafe, fixture.resources);
        Require(result.size() == 1 && !result[0],
                "Singular/horizon/near-plane prefix needs fallback");
    }

    const auto nested_singular =
        List({PushOpacity{.5}, PushTransform{{0, 0, 0, 0, 1, 0}}, FillRect{{10, 10, 30, 20}, red},
              PopTransform{}, PopOpacity{}});
    Require(!OpacityLayerHints(nested_singular, fixture.resources).at(0),
            "Singular inner transform must not manufacture tight visible ink");

    const std::array<DrawCommand, 3> unknown{DrawImage{{999}, {10, 10, 20, 20}, ImageFit::Fill},
                                             DrawGlyphRun{{999}, {{1, {10, 20}}}, red, 16},
                                             DrawIcon{VectorIcon::Play, {10, 10, 0, 20}, red}};
    for (const auto &command : unknown) {
        const auto list = List({PushOpacity{.7}, FillRect{{2, 2, 5, 5}, blue}, PushOpacity{.4},
                                command, PopOpacity{}, PopOpacity{}});
        const auto result = OpacityLayerHints(list, fixture.resources);
        Require(result.size() == 2 && !result[0] && !result[1],
                "Unknown primitive/resource must safely invalidate inner and parent hints");
    }
}

void CheckReplayRanges(Fixture &fixture)
{
    using namespace prism::render_skia::detail;
    const auto list =
        List({PushOpacity{.5}, PushTransform{{1, 0, 100, 0, 1, 80}}, PushClipRect{{0, 0, 20, 20}},
              FillRect{{2, 2, 8, 8}, red}, PopClip{}, PopTransform{}, PopOpacity{}, PushOpacity{.6},
              FillRect{{2, 2, 8, 8}, blue}, PopOpacity{}});
    const auto paint = PreparePaint(list, fixture.resources);
    Require(bool(paint), "valid scoped list preparation failed");
    DamageRegion repair;
    repair.rects.push_back({0, 0, 20, 20});
    Require(paint->ranges[0].end == 7 && paint->ranges[0].opacity_count == 1 &&
                OutsideRepair(paint->ranges[0], repair),
            "disjoint balanced transform/clip/opacity scope cannot be skipped");
    Require(!OutsideRepair(paint->ranges[7], repair) && !OutsideRepair(paint->ranges[9], repair),
            "visible scope or its closing command was culled");
    Require(!OutsideRepair(paint->ranges[0], DamageRegion::Full()),
            "full replay lost independent pixel oracle");
    const auto invalid =
        List({PushOpacity{.5}, DrawImage{{999}, {100, 80, 10, 10}, ImageFit::Fill}, PopOpacity{}});
    Require(!PreparePaint(invalid, fixture.resources), "off-repair missing resource was hidden");
}
} // namespace

int main(int argc, char **argv)
{
    try {
        const char *path = argc > 1 ? argv[1] : std::getenv("PRISM_TEST_FONT");
        if (!path || !*path) {
            path = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf";
        }
        Fixture fixture(path);
        CheckReplayRanges(fixture);
        CheckOuterPerspective(fixture);
        CheckNested(fixture);
        CheckClip(fixture);
        CheckDownscale(fixture);
        CheckLargeScale(fixture);
        CheckShadowFallback(fixture);
        CheckResources(fixture);
        CheckFallbacksAndIndexing(fixture);
        std::cout << "opacity_layer_bounds_test: local hints and independent full/partial pixels "
                     "passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "opacity_layer_bounds_test: " << error.what() << '\n';
        return 1;
    }
}
