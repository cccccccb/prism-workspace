#include "../prism/render_skia/prepared_paint_p.hpp"
#include "../prism/render_skia/render_geometry_p.hpp"
#include "../prism/render_skia/resource_table_p.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkSurface.h"
#include "prism/render_skia/raster_renderer.hpp"
#include "prism/runtime/dsl_frontend.hpp"
#include "prism/runtime/png_codec.hpp"
#include "prism/runtime/scene.hpp"
#include "prism/runtime/text_shaper.hpp"
#include "support/paint_commands.hpp"
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <variant>
#include <vector>

namespace {
void CheckPreparedText()
{
    using namespace prism;
    using namespace contracts;
    using namespace render_skia::detail;
    constexpr auto path = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf";
    ResourceTable resources;
    assert(resources.RegisterFont({1}, path));
    assert(resources.RegisterFont({37}, path));
    runtime::TextShaper shaper(path);
    const auto shaped = shaper.Shape("Prism", 21);
    DrawGlyphRun run{{37}, shaped.glyphs, {30, 180, 90, 190}, 21};
    for (auto &glyph : run.glyphs) {
        glyph.origin.x += 3.25;
        glyph.origin.y += 4.5;
    }
    PaintContentPool pool;
    const auto content = pool.Publish(pool.Reserve(), {run});
    DisplayList list{{1}, 1, {PaintInstance{content, {}}, PaintInstance{content, {}}}};
    auto prepared = PreparePaint(list, resources);
    assert(prepared && prepared->text.size() == 1);
    const auto *source = std::get_if<DrawGlyphRun>(&content->commands.front());
    const auto blob = prepared->text.at(source);
    assert(blob);
    const auto info = SkImageInfo::Make(128, 64, kBGRA_8888_SkColorType, kPremul_SkAlphaType);
    std::vector<std::uint32_t> expected(128 * 64), actual(expected.size());
    auto reference = SkSurfaces::WrapPixels(info, expected.data(), 128 * 4);
    auto output = SkSurfaces::WrapPixels(info, actual.data(), 128 * 4);
    assert(reference && output);
    const SkFont font(resources.Font(run.font), static_cast<SkScalar>(run.font_size));
    std::vector<SkGlyphID> glyphs;
    std::vector<SkPoint> positions;
    for (const auto &glyph : run.glyphs) {
        glyphs.push_back(static_cast<SkGlyphID>(glyph.glyph_index));
        positions.push_back(SkPoint::Make(static_cast<SkScalar>(glyph.origin.x),
                                          static_cast<SkScalar>(glyph.origin.y)));
    }
    const auto paint = ColorPaint(run.color);
    for (int pass = 0; pass < 3; ++pass) {
        reference->getCanvas()->clear(SK_ColorTRANSPARENT);
        output->getCanvas()->clear(SK_ColorTRANSPARENT);
        reference->getCanvas()->save();
        output->getCanvas()->save();
        reference->getCanvas()->translate(pass * 0.25f, 1);
        output->getCanvas()->translate(pass * 0.25f, 1);
        reference->getCanvas()->clipRect(SkRect::MakeWH(100, 50));
        output->getCanvas()->clipRect(SkRect::MakeWH(100, 50));
        for (int instance = 0; instance < 2; ++instance) {
            reference->getCanvas()->drawGlyphs(static_cast<int>(glyphs.size()), glyphs.data(),
                                               positions.data(), {0, 0}, font, paint);
        }
        ReplayPaintCommands(prepared->commands.Commands(), *output->getCanvas(),
                            prepared->opacity_hints, resources, nullptr, prepared->text);
        reference->getCanvas()->restore();
        output->getCanvas()->restore();
        assert(actual == expected);
        assert(prepared->text.at(source) == blob);
    }
    DrawGlyphRun empty{{1}, {}, {0, 0, 0, 255}, 16};
    DisplayList empty_list{{1}, 2, {empty}};
    auto empty_prepared = PreparePaint(empty_list, resources);
    assert(empty_prepared && empty_prepared->text.size() == 1 &&
           !empty_prepared->text.begin()->second);
    run.font = {99};
    DisplayList missing_font{{1}, 3, {run}};
    assert(!PreparePaint(missing_font, resources));
}
} // namespace

int main()
{
    CheckPreparedText();
    prism::render_skia::RasterRenderer renderer("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf");
    prism::runtime::TextShaper shaper("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf");
    assert(renderer.Ready() && shaper.Ready());
    const prism::contracts::ResourceId alternate_font{37};
    assert(
        renderer.RegisterFont(alternate_font, "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"));
    assert(shaper.RegisterFont(alternate_font, "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"));
    assert(!shaper.RegisterFont(alternate_font, "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"));
    const auto alternate_shaped = shaper.Shape(alternate_font, "Prism", 20);
    const auto shaped = shaper.Shape("Prism", 20);
    assert(shaped.glyphs.size() == 5 && shaped.width > 0);
    assert(shaped.height > 0 && alternate_shaped.glyphs.size() == shaped.glyphs.size());
    assert(alternate_shaped.width == shaped.width && alternate_shaped.height == shaped.height);
    for (std::size_t i = 0; i < shaped.glyphs.size(); ++i) {
        const auto &glyph = shaped.glyphs[i];
        const auto &alternate_glyph = alternate_shaped.glyphs[i];
        assert(glyph.glyph_index != 0 && std::isfinite(glyph.origin.x));
        assert(std::isfinite(glyph.origin.y) && glyph.origin.x >= 0);
        assert(glyph.glyph_index == alternate_glyph.glyph_index);
        assert(glyph.origin.x == alternate_glyph.origin.x);
        assert(glyph.origin.y == alternate_glyph.origin.y);
    }
    const auto larger = shaper.Shape("Prism", 40);
    assert(larger.width > shaped.width && larger.height > shaped.height);
    assert(shaper.Shape("Prism", 0).glyphs.empty());
    prism::runtime::Scene scene(
        prism::runtime::ParseBlueprint(
            "VStack(background: #102030FF) { Text(\"Prism\", font: 20, foreground: #FFFFFFFF) "
            "Card(height: 30, background: #FF0000FF).cornerRadius(5) }"),
        [&](std::string_view text, double size) { return shaper.Shape(text, size); },
        shaper.FontId());
    assert(scene.SetViewport({120, 80}));
    auto list = scene.Build(prism::contracts::WindowId{1});
    assert(list);
    auto image = prism::runtime::DecodePng(PRISM_TEST_IMAGE);
    assert(image && image->width == 4 && image->height == 4);
    assert(renderer.RegisterImage(prism::contracts::ResourceId{2}, *image));
    list->commands.emplace_back(
        prism::contracts::DrawImage{prism::contracts::ResourceId{2}, {90, 0, 4, 4}});
    std::vector<std::uint32_t> pixels(120 * 80);
    assert(renderer.Render(*list, pixels.data(), 120, 80, 120 * 4));
    // BGRA little-endian: opaque background and red card must both appear.
    assert(pixels[0] == 0xFF102030);
    bool red = false;
    for (auto pixel : pixels) {
        if (pixel == 0xFFFF0000) {
            red = true;
        }
    }
    assert(red);
    const auto card = scene.Bounds({2, 1});
    assert(pixels[static_cast<int>(card.y) * 120] ==
           0xFF102030);               // rounded corner remains background
    assert(pixels[90] == 0xFFFF0000); // PNG resource reached Skia drawImageRect
    auto alternate = prism::tests::ExpandedPaintList(*list);
    for (auto &command : alternate.commands) {
        if (auto *run = std::get_if<prism::contracts::DrawGlyphRun>(&command)) {
            run->font = alternate_font;
        }
    }
    const auto original_pixels = pixels;
    assert(renderer.Render(alternate, pixels.data(), 120, 80, 120 * 4));
    assert(pixels == original_pixels);
    auto missing_font = alternate;
    for (auto &command : missing_font.commands) {
        if (auto *run = std::get_if<prism::contracts::DrawGlyphRun>(&command)) {
            run->font = prism::contracts::ResourceId{999};
        }
    }
    assert(!renderer.Render(missing_font, pixels.data(), 120, 80, 120 * 4));
    auto missing_image = prism::tests::ExpandedPaintList(*list);
    for (auto &command : missing_image.commands) {
        if (auto *image_command = std::get_if<prism::contracts::DrawImage>(&command)) {
            image_command->image = prism::contracts::ResourceId{998};
        }
    }
    assert(!renderer.Render(missing_image, pixels.data(), 120, 80, 120 * 4));
    auto invalid = *list;
    invalid.commands.push_back(prism::contracts::PopClip{});
    assert(!renderer.Render(invalid, pixels.data(), 120, 80, 120 * 4));
    assert(!renderer.Render(*list, pixels.data(), 0, 80, 120 * 4));
    // Transparent surfaces use premultiplied alpha, including diagnostic CPU
    // targets. This is observable at rounded corners and below the glass tint.
    prism::contracts::DisplayList glass;
    glass.window = {1};
    glass.commands.emplace_back(prism::contracts::FillRect{{10, 10, 20, 20}, {255, 0, 0, 128}});
    assert(renderer.Render(glass, pixels.data(), 120, 80, 120 * 4));
    assert(pixels[0] == 0 && pixels[15 * 120 + 15] == 0x80800000);
    glass.commands.clear();
    glass.commands.emplace_back(prism::contracts::PushClipRoundedRect{{10, 10, 20, 20}, 8});
    glass.commands.emplace_back(prism::contracts::FillRect{{0, 0, 120, 80}, {255, 255, 255, 255}});
    glass.commands.emplace_back(prism::contracts::PopClip{});
    assert(renderer.Render(glass, pixels.data(), 120, 80, 120 * 4));
    assert(pixels[10 * 120 + 10] == 0 && pixels[20 * 120 + 20] == 0xFFFFFFFF);
    glass.commands.clear();
    glass.commands.emplace_back(
        prism::contracts::RoundedRectShadow{{30, 30, 20, 20}, 5, 4, 3, {0, 0, 0, 128}, false});
    glass.commands.emplace_back(prism::contracts::DrawIcon{
        prism::contracts::VectorIcon::Music, {32, 32, 16, 16}, {255, 255, 255, 255}});
    assert(renderer.Render(glass, pixels.data(), 120, 80, 120 * 4));
    assert(pixels[0] == 0 && (pixels[52 * 120 + 40] >> 24) > 0);
    bool vector_white = false;
    for (auto pixel : pixels) {
        if ((pixel & 0xFFFFFF) == 0xFFFFFF) {
            vector_white = true;
        }
    }
    assert(vector_white);
    glass.commands.clear();
    glass.commands.emplace_back(
        prism::contracts::DrawImage{{2}, {10, 10, 20, 10}, prism::contracts::ImageFit::Contain});
    assert(renderer.Render(glass, pixels.data(), 120, 80, 120 * 4));
    assert(pixels[15 * 120 + 10] == 0 && (pixels[15 * 120 + 16] >> 24) == 255);

    using namespace prism::contracts;
    glass.commands = {PushOpacity{0.5}, FillRect{{10, 10, 30, 20}, {255, 0, 0, 255}},
                      FillRect{{20, 10, 30, 20}, {0, 255, 0, 255}}, PopOpacity{}};
    assert(renderer.Render(glass, pixels.data(), 120, 80, 120 * 4));
    assert(pixels[15 * 120 + 15] == 0x80800000);
    assert(pixels[15 * 120 + 25] == 0x80008000); // overlap has one group alpha, not 0.75
    glass.commands.insert(glass.commands.begin(), PushOpacity{0.5});
    glass.commands.emplace_back(PopOpacity{});
    assert(renderer.Render(glass, pixels.data(), 120, 80, 120 * 4));
    assert(pixels[15 * 120 + 25] == 0x40004000);

    glass.commands = {PushOpacity{-0.1}, PopOpacity{}};
    assert(!renderer.Render(glass, pixels.data(), 120, 80, 120 * 4));
    glass.commands = {PushOpacity{1.1}, PopOpacity{}};
    assert(!renderer.Render(glass, pixels.data(), 120, 80, 120 * 4));
    glass.commands = {PushOpacity{std::nan("")}, PopOpacity{}};
    assert(!renderer.Render(glass, pixels.data(), 120, 80, 120 * 4));
    glass.commands = {PushOpacity{0.5}, PopClip{}};
    assert(!renderer.Render(glass, pixels.data(), 120, 80, 120 * 4));
    glass.commands = {PushOpacity{0.5}, PushTransform{}, PopOpacity{}, PopTransform{}};
    assert(!renderer.Render(glass, pixels.data(), 120, 80, 120 * 4));
}
