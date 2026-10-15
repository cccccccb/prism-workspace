#include "prism/contracts/paint_content.hpp"
#include "prism/render_skia/gles_renderer.hpp"
#include "support/paint_cache_snapshot_fault.hpp"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace prism;
using namespace contracts;
using render_skia::GlesRenderer;
using render_skia::GlesRendererOptions;
using render_skia::PaintCacheOptions;
using render_skia::PaintCachePolicy;
using render_skia::PaintCacheStats;
constexpr int width = 256, height = 192;
constexpr std::uint64_t context_id = 401;
constexpr const char *font_path = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf";
using Pixels = std::vector<std::uint8_t>;

[[noreturn]] void Fail(const std::string &detail)
{
    std::cerr << "paint_layer_cache_test: " << detail << '\n';
    std::abort();
}

void Require(bool value, const std::string &detail)
{
    if (!value) {
        Fail(detail);
    }
}

struct Target {
    EGLSurface surface{EGL_NO_SURFACE};
    GpuTargetIdentity identity{};
};

class EglFixture {
public:
    EglFixture()
    {
        const auto get_display = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
            eglGetProcAddress("eglGetPlatformDisplayEXT"));
        Require(get_display, "surfaceless display entry point missing");
        display_ = get_display(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
        Require(display_ != EGL_NO_DISPLAY && eglInitialize(display_, nullptr, nullptr),
                "surfaceless EGL initialization failed");
        Require(eglBindAPI(EGL_OPENGL_ES_API), "GLES unavailable");
        const EGLint attributes[] = {EGL_SURFACE_TYPE,
                                     EGL_PBUFFER_BIT,
                                     EGL_RENDERABLE_TYPE,
                                     EGL_OPENGL_ES3_BIT,
                                     EGL_RED_SIZE,
                                     8,
                                     EGL_GREEN_SIZE,
                                     8,
                                     EGL_BLUE_SIZE,
                                     8,
                                     EGL_ALPHA_SIZE,
                                     8,
                                     EGL_SAMPLES,
                                     0,
                                     EGL_NONE};
        EGLint count{};
        Require(eglChooseConfig(display_, attributes, &config_, 1, &count) && count == 1,
                "single-sample RGBA pbuffer configuration unavailable");
        context_ = CreateContext();
        foreign_ = CreateContext();
        primary = Create();
        Current(primary);
        Require(glGetString(GL_RENDERER), "GLES renderer missing");
        GLint samples{};
        glGetIntegerv(GL_SAMPLES, &samples);
        Require(samples == 0 && glGetError() == GL_NO_ERROR,
                "exact cache gate requires a non-MSAA framebuffer");
        std::cout << "Paint layer cache GLES: " << glGetString(GL_RENDERER) << '\n';
    }

    ~EglFixture()
    {
        eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        for (auto surface : surfaces_) {
            eglDestroySurface(display_, surface);
        }
        eglDestroyContext(display_, foreign_);
        eglDestroyContext(display_, context_);
        eglTerminate(display_);
    }

    Target Create()
    {
        const EGLint attributes[] = {EGL_WIDTH, width, EGL_HEIGHT, height, EGL_NONE};
        const auto surface = eglCreatePbufferSurface(display_, config_, attributes);
        Require(surface != EGL_NO_SURFACE, "pbuffer creation failed");
        surfaces_.push_back(surface);
        return {surface, NextIdentity()};
    }

    GpuTargetIdentity NextIdentity()
    {
        return {context_id, next_surface_++, 1};
    }

    void Current(const Target &target, bool foreign = false)
    {
        Require(
            eglMakeCurrent(display_, target.surface, target.surface, foreign ? foreign_ : context_),
            "EGL target/context switch failed");
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }

    Target primary;

private:
    EGLContext CreateContext()
    {
        const EGLint attributes[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
        const auto context = eglCreateContext(display_, config_, EGL_NO_CONTEXT, attributes);
        Require(context != EGL_NO_CONTEXT, "GLES context creation failed");
        return context;
    }

    EGLDisplay display_{EGL_NO_DISPLAY};
    EGLConfig config_{};
    EGLContext context_{EGL_NO_CONTEXT}, foreign_{EGL_NO_CONTEXT};
    std::uint64_t next_surface_{1};
    std::vector<EGLSurface> surfaces_;
};

Pixels Read(int w = width, int h = height)
{
    Pixels pixels(static_cast<std::size_t>(w) * h * 4);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    Require(glGetError() == GL_NO_ERROR, "pixel readback failed");
    return pixels;
}

void Exact(const Pixels &actual, const Pixels &expected, const std::string &label)
{
    if (actual == expected) {
        return;
    }
    std::size_t changed{};
    int maximum{};
    for (std::size_t i = 0; i < std::min(actual.size(), expected.size()); ++i) {
        changed += actual[i] != expected[i];
        maximum = std::max(maximum, std::abs(int(actual[i]) - int(expected[i])));
    }
    Fail(label + ": differing channels=" + std::to_string(changed) +
         ", maximum error=" + std::to_string(maximum));
}

PaintCacheOptions Enabled()
{
    PaintCacheOptions options;
    options.policy = PaintCachePolicy::ExactIsolation;
    options.minimum_draws = 1;
    options.minimum_glyphs = 1;
    return options;
}

GlesRendererOptions Options(PaintCacheOptions cache = {})
{
    GlesRendererOptions options;
    options.paint_cache = cache;
    return options;
}

void Bounded(const PaintCacheStats &stats, const PaintCacheOptions &options)
{
    Require(stats.live_entries <= options.max_entries, "entry budget exceeded");
    Require(stats.resident_bytes <= options.budget_bytes &&
                stats.retired_bytes <= options.budget_bytes - stats.resident_bytes &&
                stats.peak_bytes <= options.budget_bytes,
            "resident/retired/peak allocation budget exceeded");
}

std::vector<DrawCommand> Compact(Color color = {230, 70, 100, 220})
{
    return {FillRoundedRect{{24.25, 30.5, 76, 42}, 7, color},
            FillRect{{52.75, 41.25, 54, 28}, {40, 180, 130, 170}},
            DrawGlyphRun{
                {1}, {{36, {28.125, 58.375}}, {74, {43.5, 58.375}}}, {241, 245, 252, 230}, 18}};
}

std::vector<DrawCommand> Detailed(bool blurred_shadow = false, double inner_opacity = 1)
{
    auto result = Compact();
    if (blurred_shadow) {
        result.emplace_back(
            RoundedRectShadow{{12.25, 15.5, 180, 132}, 12, 3.25, -2.5, {10, 20, 40, 90}, false});
    }
    result.emplace_back(StrokeRoundedRect{{14.5, 17.25, 178, 129}, 12, .75, {210, 220, 240, 180}});
    result.emplace_back(PushClipRoundedRect{{6.25, 4.5, 218, 172}, 8.5});
    result.emplace_back(PushOpacity{inner_opacity});
    result.emplace_back(FillRect{{68.125, 58.25, 75, 55}, {50, 100, 230, 110}});
    result.emplace_back(FillContour{Contour{{{100.25, 48.5}, {157.5, 56.25}, {120.5, 105.75}}},
                                    {240, 150, 70, 180}});
    result.emplace_back(PopOpacity{});
    result.emplace_back(PopClip{});
    result.emplace_back(PushOpacity{0});
    result.emplace_back(PushOpacity{1});
    result.emplace_back(FillRect{{45.125, 40.25, 30, 20}, {255, 0, 255, 255}});
    result.emplace_back(PopOpacity{});
    result.emplace_back(PopOpacity{});
    for (unsigned line = 0; line < 3; ++line) {
        DrawGlyphRun run;
        run.font = {1};
        run.font_size = 12.5 + line * 4.25;
        run.color = {static_cast<std::uint8_t>(240 - line * 30), 220, 245, 225};
        constexpr std::array<std::uint32_t, 8> glyphs{36, 37, 74, 83, 84, 92, 68, 0};
        for (unsigned i = 0; i < 32; ++i) {
            run.glyphs.push_back(
                {glyphs[i % glyphs.size()], {-7.375 + i * 6.125, 100.125 + line * 23.5}});
        }
        result.emplace_back(std::move(run));
    }
    return result;
}

DisplayList Frame(const std::shared_ptr<const PaintContent> &content, double alpha = .5,
                  double x = 0, double y = 0, Color background = {27, 43, 69, 255})
{
    return {{1},
            1,
            {FillRect{{0, 0, width, height}, background},
             PaintInstance{content, {PushTransform{{1, 0, x, 0, 1, y}}, PushOpacity{alpha}}},
             PushOpacity{.37}, FillRoundedRect{{182.25, 10.5, 45, 23}, 6, {190, 90, 230, 180}},
             PopOpacity{}}};
}

std::vector<Pixels> Reference(EglFixture &egl, const std::vector<DisplayList> &frames)
{
    egl.Current(egl.primary);
    GlesRenderer renderer(font_path, egl.primary.identity);
    Require(renderer.Ready(), "reference renderer unavailable");
    std::vector<Pixels> result;
    for (const auto &frame : frames) {
        Require(renderer.Render(frame, egl.primary.identity, width, height),
                "reference rendering failed");
        result.push_back(Read());
    }
    const auto stats = renderer.GetRenderStats().paint_cache;
    Require(stats.hits == 0 && stats.builds == 0 && stats.resident_bytes == 0,
            "disabled renderer used retained pixels");
    renderer.Close();
    return result;
}

PaintCacheStats Sequence(EglFixture &egl, const std::vector<DisplayList> &frames,
                         const PaintCacheOptions &options, const std::string &label)
{
    const auto reference = Reference(egl, frames);
    egl.Current(egl.primary);
    GlesRenderer renderer(font_path, egl.primary.identity, Options(options));
    Require(renderer.Ready(), label + ": cached renderer unavailable");
    for (std::size_t i = 0; i < frames.size(); ++i) {
        Require(renderer.Render(frames[i], egl.primary.identity, width, height),
                label + ": cached rendering failed");
        Exact(Read(), reference[i], label + " frame" + std::to_string(i));
        Bounded(renderer.GetRenderStats().paint_cache, options);
    }
    const auto stats = renderer.GetRenderStats().paint_cache;
    renderer.Close();
    Require(!renderer.Ready() && renderer.GetRenderStats().paint_cache.resident_bytes == 0 &&
                renderer.GetRenderStats().paint_cache.retired_bytes == 0,
            label + ": Close retained cache allocation accounting");
    return stats;
}

void QualityAndMovement(EglFixture &egl)
{
    PaintContentPool pool;
    const auto content = pool.Publish(pool.Reserve(), Detailed());
    std::vector<DisplayList> frames{Frame(content, .5, 24, 8), Frame(content, .5, 24, 8),
                                    Frame(content, .001, 17, 3, {255, 255, 255, 255}),
                                    Frame(content, .37, 35, 4, {0, 0, 0, 255}),
                                    Frame(content, .999, 24, 8, {127, 2, 254, 255})};
    for (std::size_t i = 0; i < frames.size(); ++i) {
        frames[i].generation = 100 + i;
    }
    const auto stats = Sequence(egl, frames, Enabled(), "glyph/AA/opacity/integer movement");
    Require(stats.builds == 1 && stats.hits >= 4 && stats.reused_glyphs >= 96 &&
                stats.reused_draws > 0,
            "unchanged content was not reused across opacity/integer movement/metadata");

    const auto branch =
        pool.Publish(pool.Reserve(), {PaintInstance{content, {PushOpacity{1}}},
                                      PaintInstance{content, {PushOpacity{0}}},
                                      FillRect{{120, 140, 35, 10}, {220, 50, 80, 130}}});
    auto first = Frame(branch, .31, 24, 8);
    auto next = first;
    auto &instance = std::get<PaintInstance>(next.commands[1]);
    instance.scopes.emplace_back(PushOpacity{1});
    const auto nested = Sequence(egl, {first, first, next, next}, Enabled(),
                                 "nested zero/one opacity and suffix scopes");
    Require(nested.builds == 2 && nested.hits == 2,
            "non-isolating opacity scopes did not preserve cache admission and hint alignment");

    auto shared = Frame(content, .5, 24, 8);
    shared.commands.insert(
        shared.commands.begin() + 2,
        PaintInstance{content, {PushTransform{{1, 0, 38, 0, 1, 4}}, PushOpacity{.71}}});
    const auto repeated = Sequence(egl, {shared, shared}, Enabled(), "repeated shared content");
    Require(repeated.builds == 1 && repeated.hits >= 3,
            "shared occurrences were omitted or separately rasterized");

    for (double origin : {-100000.0, 100000.0}) {
        const auto distant = pool.Publish(
            pool.Reserve(),
            {FillRoundedRect{{origin + 24.1, 20.2, 82.2, 34.1}, 5.1, {80, 150, 230, 190}},
             DrawGlyphRun{{1},
                          {{36, {origin + 28.1, 45.2}}, {74, {origin + 43.2, 45.1}}},
                          {240, 245, 250, 230},
                          18}});
        const auto far_stats =
            Sequence(egl, {Frame(distant, .5, -origin), Frame(distant, .7, 17 - origin)}, Enabled(),
                     "large signed coordinates retain device glyph phase");
        Require(far_stats.builds == 1 && far_stats.hits == 1,
                "integer translation did not reuse large-origin content");
    }
}

void PolicyBoundaries(EglFixture &egl)
{
    PaintContentPool pool;
    const auto content = pool.Publish(pool.Reserve(), Compact());
    const std::vector<std::pair<std::string, std::vector<DrawCommand>>> scratch_cases{
        {"blurred shadow", Detailed(true)},
        {"nested partial opacity", Detailed(false, .63)},
        {"original detailed blur and nested isolation", Detailed(true, .63)},
        {"blurred contour shadow",
         {ContourShadow{Contour{{{30.25, 30.5}, {98.5, 38.25}, {55.5, 89.75}}},
                        3.25,
                        -2.5,
                        {80, 120, 220, 180},
                        false}}}};
    for (const auto &[name, commands] : scratch_cases) {
        const auto frame = Frame(pool.Publish(pool.Reserve(), commands), .5, 24, 8);
        const auto stats = Sequence(egl, {frame, frame}, Enabled(), name);
        Require(stats.builds == 0 && stats.hits == 0 && stats.policy_bypasses > 0,
                name + " allocated an unaccounted filter or nested isolation surface");
    }
    std::vector<std::pair<std::string, std::vector<PaintScope>>> transforms{
        {"fractional translation", {PushTransform{{1, 0, .25, 0, 1, 0}}, PushOpacity{.5}}},
        {"small scale", {PushTransform{{1.0001, 0, 0, 0, 1, 0}}, PushOpacity{.5}}},
        {"rotation", {PushTransform{{0, -1, 140, 1, 0, 0}}, PushOpacity{.5}}}};
    PushProjectiveTransform projective;
    projective.matrix.values = {1, 0, 0, 0, 1, 0, .001, 0, 1};
    transforms.push_back({"perspective", {projective, PushOpacity{.5}}});
    transforms.push_back(
        {"fractional suffix", {PushOpacity{.5}, PushTransform{{1, 0, .25, 0, 1, 0}}}});
    for (const auto &[name, scopes] : transforms) {
        auto frame = Frame(content);
        std::get<PaintInstance>(frame.commands[1]).scopes = scopes;
        const auto stats = Sequence(egl, {frame, frame}, Enabled(), name);
        Require(stats.builds == 0 && stats.hits == 0 && stats.policy_bypasses > 0,
                name + " did not decline unsupported raster quality");
    }
    for (double opacity : {0.0, 1.0}) {
        const auto frame = Frame(content, opacity);
        const auto stats = Sequence(egl, {frame, frame}, Enabled(), "non-isolated opacity");
        Require(stats.builds == 0 && stats.hits == 0, "non-isolated primitive grouping was cached");
    }
    auto ungrouped = Frame(content);
    std::get<PaintInstance>(ungrouped.commands[1]).scopes.clear();
    Require(Sequence(egl, {ungrouped, ungrouped}, Enabled(), "no isolation").builds == 0,
            "ordinary content introduced an extra isolation");

    auto clipped = Frame(content);
    clipped.commands.insert(clipped.commands.begin() + 1,
                            PushClipRoundedRect{{20, 20, 55, 45}, 13});
    clipped.commands.insert(clipped.commands.end() - 3, PopClip{});
    const auto rejected = Sequence(egl, {clipped, clipped}, Enabled(), "crossing AA clip");
    Require(rejected.builds == 0 && rejected.policy_bypasses > 0,
            "crossing ancestor AA clip was cached");
    clipped.commands[1] = PushClipContour{Contour{{{0, 0}, {250, 0}, {0, 185}}}};
    Require(Sequence(egl, {clipped, clipped}, Enabled(), "ancestor contour").builds == 0,
            "ancestor contour was treated as its bounding rectangle");
    clipped.commands[1] = PushClipRoundedRect{{0, 0, width, height}, 12};
    const auto contained = Sequence(egl, {clipped, clipped}, Enabled(), "contained RRect");
    Require(contained.builds == 1 && contained.hits == 1,
            "proved contained RRect did not admit isolated content");
    clipped.commands[1] = PushClipRect{{45.25, 38.75, 30.5, 24.5}};
    const auto cropped = Sequence(egl, {clipped, clipped}, Enabled(), "cropping binary clip");
    Require(cropped.builds == 0 && cropped.hits == 0 && cropped.policy_bypasses > 0,
            "cropping binary clip changed the baseline layer origin but admitted cache");
    clipped.commands[1] = PushClipRect{{10.25, 18.75, 120.5, 80.5}};
    const auto binary = Sequence(egl, {clipped, clipped}, Enabled(), "containing binary clip");
    Require(binary.builds == 1 && binary.hits == 1,
            "containing outward-rounded hard clip did not admit isolated content");

    auto ancestor = Frame(content);
    ancestor.commands.insert(ancestor.commands.begin() + 1, PushOpacity{.6});
    ancestor.commands.insert(ancestor.commands.end() - 3, PopOpacity{});
    const auto nested = Sequence(egl, {ancestor, ancestor}, Enabled(), "ancestor isolation");
    Require(nested.builds == 0 && nested.hits == 0 && nested.policy_bypasses > 0,
            "ancestor isolation admitted an ambiguous parent device origin");
}

void FloatRasterOrigins(EglFixture &egl)
{
    PaintContentPool pool;
    const auto half_below = std::nextafter(.5F, 0.0F);
    const auto twice_below = std::nextafter(half_below, 0.0F);
    const auto content = pool.Publish(
        pool.Reserve(), {FillRoundedRect{{.1, 20.2, 34.2, 19.1}, 2.1, {90, 170, 230, 190}},
                         DrawGlyphRun{{1},
                                      {{36, {half_below, 35.1}}, {74, {18.2 + twice_below, 35.2}}},
                                      {240, 245, 250, 230},
                                      18.2}});
    const auto cropped = Frame(content);
    const auto rejected = Sequence(egl, {cropped, cropped}, Enabled(),
                                   "boundary-adjacent glyph phase at cropped viewport");
    Require(rejected.builds == 0 && rejected.hits == 0 && rejected.policy_bypasses > 0,
            "cropped glyph layer admitted an inequivalent raster origin");

    const auto contained = Sequence(
        egl, {Frame(content, .5, 24, 8), Frame(content, .5, 24, 8), Frame(content, .73, 25, 9)},
        Enabled(), "boundary-adjacent and non-dyadic phase with identical layer CTM");
    Require(contained.builds == 1 && contained.hits >= 2,
            "fully contained boundary-adjacent glyphs did not retain an exact raster");

    for (double origin : {-100000.0, 100000.0}) {
        const auto shifted = pool.Publish(
            pool.Reserve(),
            {PushTransform{{1, 0, -origin, 0, 1, 0}},
             FillRoundedRect{{origin + .1, 20.2, 34.2, 19.1}, 2.1, {90, 170, 230, 190}},
             DrawGlyphRun{{1},
                          {{36, {origin + .1, 35.2}}, {74, {origin + 18.2, 35.1}}},
                          {240, 245, 250, 230},
                          18.2},
             PopTransform{}});
        const auto stats =
            Sequence(egl, {Frame(shifted, .5, 24, 8), Frame(shifted, .73, 25, 9)}, Enabled(),
                     "non-dyadic glyphs with internal large integer cancellation");
        Require(stats.builds == 1 && stats.hits == 1,
                "internal integer cancellation changed exact retained glyph phase");
    }
}

void RepairThenFull(EglFixture &egl)
{
    PaintContentPool pool;
    const auto content = pool.Publish(pool.Reserve(), Detailed());
    const DisplayList before{{1}, 1, {FillRect{{0, 0, width, height}, {27, 43, 69, 255}}}};
    const auto after = Frame(content, .8, 24, 8);
    const auto cropped = Frame(content, .8, -40, 8);
    const auto expected = Reference(egl, {before, after, cropped});
    egl.Current(egl.primary);
    const auto options = Enabled();
    GlesRenderer renderer(font_path, egl.primary.identity, Options(options));
    Require(renderer.Render(before, egl.primary.identity, width, height), "repair setup failed");
    const DamageRegion repair{false, {{20, 30, 37, 45}}};
    Require(renderer.Render(after, egl.primary.identity, width, height, repair),
            "cached partial repair failed");
    Require(renderer.GetRenderStats().paint_cache.builds == 0 &&
                renderer.GetRenderStats().paint_cache.hits == 0 &&
                renderer.GetRenderStats().paint_cache.policy_bypasses > 0,
            "cold partial repair admitted a cropped isolation raster");
    const auto partial = Read();
    auto repaired = expected[0];
    for (int y = 30; y < 75; ++y) {
        for (int x = 20; x < 57; ++x) {
            const auto index = (static_cast<std::size_t>(height - y - 1) * width + x) * 4;
            std::copy_n(expected[1].begin() + index, 4, repaired.begin() + index);
        }
    }
    Exact(partial, repaired, "partial repair leaves outside bytes unchanged");
    Require(renderer.Render(after, egl.primary.identity, width, height),
            "full replay after partial repair failed");
    Exact(Read(), expected[1], "full cache contents after partial repair");
    Require(renderer.GetRenderStats().paint_cache.builds == 1,
            "fully contained replay did not build after partial repair fallback");
    Require(renderer.Render(after, egl.primary.identity, width, height), "warm full replay failed");
    Exact(Read(), expected[1], "warm full replay pixels");
    const auto hits = renderer.GetRenderStats().paint_cache.hits;
    Require(renderer.Render(after, egl.primary.identity, width, height, repair),
            "warm partial repair fallback failed");
    Exact(Read(), expected[1], "warm partial repair fallback pixels");
    Require(renderer.GetRenderStats().paint_cache.hits == hits,
            "partial repair reused a raster with a different baseline origin");
    const DamageRegion covering{false, {{8, 4, 120, 180}, {128, 4, 120, 180}}};
    const auto partial_renders = renderer.GetRenderStats().partial_renders;
    Require(renderer.Render(after, egl.primary.identity, width, height, covering),
            "repair union covering the entire layer failed");
    Require(renderer.GetRenderStats().partial_renders == partial_renders + 1,
            "covering repair union was normalized into a full render");
    Exact(Read(), expected[1], "covering repair union pixels");
    Require(renderer.GetRenderStats().paint_cache.builds == 1 &&
                renderer.GetRenderStats().paint_cache.hits >= 2,
            "fully covering repair union discarded a reusable isolation raster");
    const auto covered_hits = renderer.GetRenderStats().paint_cache.hits;
    Require(renderer.Render(cropped, egl.primary.identity, width, height),
            "cropped viewport fallback failed");
    Exact(Read(), expected[2], "cropped viewport fallback pixels");
    Require(renderer.GetRenderStats().paint_cache.hits == covered_hits,
            "viewport cropping reused a raster with a different baseline origin");
    renderer.Close();
}

runtime::DecodedImage Image(bool replacement)
{
    return {2, 2,
            replacement ? std::vector<std::uint8_t>{30, 230, 90, 255, 210, 80, 240, 100, 240, 190,
                                                    20, 150, 40, 160, 220, 255}
                        : std::vector<std::uint8_t>{240, 50, 80, 255, 30, 180, 220, 180, 80, 220,
                                                    120, 130, 240, 180, 60, 255}};
}

void ResourceEpochs(EglFixture &egl)
{
    PaintContentPool pool;
    auto commands = Compact();
    commands.emplace_back(DrawImage{{2}, {110.25, 27.5, 34, 27}, ImageFit::Cover});
    const auto content = pool.Publish(pool.Reserve(), commands);
    const auto frame = Frame(content);
    std::vector<Pixels> expected;
    egl.Current(egl.primary);
    {
        GlesRenderer reference(font_path, egl.primary.identity);
        for (bool replacement : {false, true}) {
            Require(reference.RegisterImage({2}, Image(replacement)) &&
                        reference.Render(frame, egl.primary.identity, width, height),
                    "resource reference failed");
            expected.push_back(Read());
        }
        reference.Close();
    }
    GlesRenderer renderer(font_path, egl.primary.identity, Options(Enabled()));
    Require(renderer.RegisterImage({2}, Image(false)), "initial image registration failed");
    for (unsigned step = 0; step < 2; ++step) {
        if (step) {
            Require(renderer.RegisterImage({2}, Image(true)), "image replacement failed");
        }
        const auto builds = renderer.GetRenderStats().paint_cache.builds;
        for (unsigned repeat = 0; repeat < 2; ++repeat) {
            Require(renderer.Render(frame, egl.primary.identity, width, height),
                    "resource cache replay failed");
            Exact(Read(), expected[step], "resource replacement invalidation");
        }
        Require(renderer.GetRenderStats().paint_cache.builds == builds + 1,
                "resource epoch did not rebuild isolated content exactly once");
    }
    const auto before = Read();
    renderer.UnregisterImage({2});
    Require(!renderer.Render(frame, egl.primary.identity, width, height),
            "cached pixels concealed an unavailable image resource");
    Exact(Read(), before, "missing resource must not clear target");
    Require(renderer.RegisterImage({2}, Image(false)) &&
                renderer.Render(frame, egl.primary.identity, width, height),
            "image resource recovery failed");
    Exact(Read(), expected[0], "image recovery after invalidation");
    const auto builds = renderer.GetRenderStats().paint_cache.builds;
    Require(renderer.RegisterFont({7}, font_path), "additional font registration failed");
    Require(renderer.Render(frame, egl.primary.identity, width, height),
            "font epoch replay failed");
    Exact(Read(), expected[0], "font epoch invalidation pixels");
    Require(renderer.GetRenderStats().paint_cache.builds == builds + 1,
            "global resource epoch did not invalidate a retained raster");
    renderer.Close();
}

class Framebuffer {
public:
    explicit Framebuffer(GpuTargetIdentity value) : identity(value)
    {
        glGenFramebuffers(1, &framebuffer_);
        glGenTextures(1, &texture_);
        Resize(128, 96);
    }

    ~Framebuffer()
    {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDeleteFramebuffers(1, &framebuffer_);
        glDeleteTextures(1, &texture_);
    }

    void Resize(int w, int h)
    {
        glBindTexture(GL_TEXTURE_2D, texture_);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        Bind();
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture_, 0);
        Require(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE &&
                    glGetError() == GL_NO_ERROR,
                "actual framebuffer resize failed");
        if (w_) {
            ++identity.resize_generation;
        }
        w_ = w;
        h_ = h;
    }

    void Bind()
    {
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
    }

    GpuTargetIdentity identity;

private:
    GLuint framebuffer_{}, texture_{};
    int w_{}, h_{};
};

void TargetLifetimes(EglFixture &egl)
{
    PaintContentPool pool;
    const auto content = pool.Publish(pool.Reserve(), Compact());
    const auto frame = Frame(content);
    const auto second = egl.Create();
    const auto expected = Reference(egl, {frame})[0];
    egl.Current(egl.primary);
    GlesRenderer renderer(font_path, egl.primary.identity, Options(Enabled()));
    for (const auto &target : {egl.primary, second, egl.primary, second}) {
        egl.Current(target);
        Require(renderer.Render(frame, target.identity, width, height),
                "same-size FBO0 target cache replay failed");
        Exact(Read(), expected, "same-size target lifetime isolation");
    }
    Require(renderer.GetRenderStats().paint_cache.builds == 2 &&
                renderer.GetRenderStats().paint_cache.hits >= 2,
            "target lifetimes did not retain separate reusable rasters");
    Require(renderer.ReleaseTarget(egl.primary.identity) && renderer.ReleaseTarget(second.identity),
            "retained target release failed");
    renderer.Close();
    egl.Current(egl.primary);

    std::vector<Pixels> resized;
    for (bool cached : {false, true}) {
        GlesRenderer pass(font_path, egl.primary.identity,
                          Options(cached ? Enabled() : PaintCacheOptions{}));
        Framebuffer target(egl.NextIdentity());
        for (unsigned step = 0; step < 2; ++step) {
            const int w = step ? 160 : 128, h = step ? 112 : 96;
            const auto stale = target.identity;
            if (step) {
                target.Resize(w, h);
            }
            target.Bind();
            const auto builds = pass.GetRenderStats().paint_cache.builds;
            Require(pass.Render(frame, target.identity, w, h), "resized target cache failed");
            const auto pixels = Read(w, h);
            if (cached) {
                Exact(pixels, resized[step], "real storage generation invalidation");
                Require(pass.GetRenderStats().paint_cache.builds == builds + 1,
                        "new target dimensions/generation reused a stale raster");
            } else {
                resized.push_back(pixels);
            }
            Require(pass.Render(frame, target.identity, w, h), "resized warm replay failed");
            Exact(Read(w, h), pixels, "resized warm replay pixels");
            if (step) {
                Require(!pass.Render(frame, stale, w, h) && !pass.ReleaseTarget(stale),
                        "stale generation drew or released current target");
            }
        }
        Require(pass.ReleaseTarget(target.identity), "resized cache cleanup failed");
        pass.Close();
    }
    egl.Current(egl.primary);
}

void BudgetAndChurn(EglFixture &egl)
{
    PaintContentPool pool;
    const auto id = pool.Reserve();
    const auto first = pool.Publish(id, Compact());
    const auto other = pool.Publish(pool.Reserve(), Compact({70, 140, 230, 190}));
    const auto base = Frame(first);
    std::vector<PaintCacheOptions> rejected;
    auto option = Enabled();
    option.budget_bytes = 1;
    rejected.push_back(option);
    option = Enabled();
    option.max_layer_bytes = 1;
    rejected.push_back(option);
    option = Enabled();
    option.max_side = 1;
    rejected.push_back(option);
    for (const auto &options : rejected) {
        const auto stats = Sequence(egl, {base, base}, options, "budget rejection fallback");
        Require(stats.builds == 0 && stats.hits == 0 && stats.budget_bypasses > 0,
                "unrepresentable cache budget did not bypass allocation");
    }
    option = Enabled();
    option.max_entries = 1;
    std::vector<DisplayList> alternating;
    for (unsigned i = 0; i < 8; ++i) {
        alternating.push_back(Frame(i % 2 ? first : other));
    }
    const auto evicted = Sequence(egl, alternating, option, "single entry eviction");
    Require(evicted.builds >= 2 && evicted.evictions > 0 && evicted.live_entries <= 1,
            "entry pressure neither evicted nor rebuilt retained content");

    auto pair = base;
    pair.commands.insert(pair.commands.begin() + 2, PaintInstance{other, {PushOpacity{.6}}});
    const auto expected = Reference(egl, {pair})[0];
    GlesRenderer renderer(font_path, egl.primary.identity, Options(Enabled()));
    for (unsigned i = 0; i < 3; ++i) {
        const auto builds = renderer.GetRenderStats().paint_cache.builds;
        Require(renderer.Render(pair, egl.primary.identity, width, height),
                "per-frame cache admission failed");
        Exact(Read(), expected, "one build per frame pixels");
        const auto stats = renderer.GetRenderStats().paint_cache;
        Require(stats.builds - builds <= 1, "per-frame build allowance exceeded");
    }
    Require(renderer.GetRenderStats().paint_cache.builds == 2 &&
                renderer.GetRenderStats().paint_cache.hits >= 3,
            "build allowance did not admit the deferred independent instance");
    renderer.Close();

    std::vector<DisplayList> revisions;
    for (unsigned i = 0; i < 24; ++i) {
        revisions.push_back(Frame(
            pool.Publish(id, Compact({static_cast<std::uint8_t>(40 + i * 5), 120, 210, 190}))));
    }
    const auto final_pixels = Reference(egl, {revisions.back()})[0];
    option = Enabled();
    option.budget_bytes = 256 * 1024;
    option.max_layer_bytes = 256 * 1024;
    option.max_entries = 2;
    GlesRenderer churn(font_path, egl.primary.identity, Options(option));
    for (const auto &frame : revisions) {
        Require(churn.Render(frame, egl.primary.identity, width, height),
                "in-flight revision pressure must retain direct-draw fallback");
        Bounded(churn.GetRenderStats().paint_cache, option);
    }
    Exact(Read(), final_pixels, "in-flight changed revisions must not reuse old pixels");
    Require(churn.GetRenderStats().paint_cache.builds > 0,
            "in-flight budget case did not allocate a retained raster");
    churn.Close();
    Require(churn.GetRenderStats().paint_cache.resident_bytes == 0 &&
                churn.GetRenderStats().paint_cache.retired_bytes == 0,
            "Close leaked resident/retired cache accounting");
}

void SameFrameRevisions(EglFixture &egl)
{
    PaintContentPool pool;
    const auto id = pool.Reserve();
    const auto old = pool.Publish(id, Compact());
    const auto next = pool.Publish(id, Compact({70, 140, 230, 190}));
    auto mixed = Frame(old);
    mixed.commands.insert(
        mixed.commands.begin() + 2,
        PaintInstance{next, {PushTransform{{1, 0, 96, 0, 1, 0}}, PushOpacity{.6}}});
    const auto current = Frame(next);
    const auto stats = Sequence(egl, {mixed, mixed, current, current}, Enabled(),
                                "old and new content revisions in the same frame");
    Require(stats.builds > 0 && stats.hits > 0 && stats.evictions > 0,
            "same-frame revisions did not retire pending capture and recover reuse");
}

void FailedCaptureAttemptLimit(EglFixture &egl)
{
    PaintContentPool pool;
    const auto id = pool.Reserve();
    const auto wide = pool.Publish(id, {FillRect{{20.25, 30.5, 180, 100}, {220, 80, 140, 190}}});
    const auto small = pool.Publish(id, Compact());
    auto failing = Frame(wide);
    failing.commands.insert(failing.commands.begin() + 2, PaintInstance{small, {PushOpacity{.6}}});
    const auto recovered = Frame(small);
    const auto expected = Reference(egl, {failing, recovered});

    auto options = Enabled();
    GlesRenderer renderer(font_path, egl.primary.identity, Options(options));
    prism::tests::paint_cache_fault::ArmNextFailure();
    Require(renderer.Render(failing, egl.primary.identity, width, height),
            "failed native layer capture prevented direct replay");
    Exact(Read(), expected[0], "failed native layer capture preserves direct pixels");
    const auto failed = renderer.GetRenderStats().paint_cache;
    Bounded(failed, options);
    Require(failed.build_failures == 1 && failed.builds == 0 && failed.hits == 0 &&
                failed.budget_bypasses > 0 && failed.peak_bytes > 0 &&
                prism::tests::paint_cache_fault::Failures() == 1,
            "failed capture did not consume the frame's sole admission attempt");
    prism::tests::paint_cache_fault::Disarm();

    for (unsigned repeat = 0; repeat < 2; ++repeat) {
        Require(renderer.Render(recovered, egl.primary.identity, width, height),
                "cache admission failed after snapshot rejection");
        Exact(Read(), expected[1], "snapshot rejection recovery pixels");
        Bounded(renderer.GetRenderStats().paint_cache, options);
    }
    const auto resumed = renderer.GetRenderStats().paint_cache;
    Require(resumed.build_failures == 1 && resumed.builds == 1 && resumed.hits == 1,
            "failed capture disabled subsequent valid cache admission");
    renderer.Close();
    Require(renderer.GetRenderStats().paint_cache.resident_bytes == 0 &&
                renderer.GetRenderStats().paint_cache.retired_bytes == 0,
            "failed capture cleanup retained backing charges");
}

void ForeignContext(EglFixture &egl)
{
    PaintContentPool pool;
    const auto content = pool.Publish(pool.Reserve(), Compact());
    const auto frame = Frame(content);
    egl.Current(egl.primary);
    GlesRenderer renderer(font_path, egl.primary.identity, Options(Enabled()));
    Require(renderer.Render(frame, egl.primary.identity, width, height),
            "foreign-context cache source failed");
    Read();
    Require(renderer.GetRenderStats().paint_cache.builds == 1,
            "foreign-context test did not create a cached texture");
    egl.Current(egl.primary, true);
    std::array<GLuint, 64> sentinels{};
    glGenTextures(sentinels.size(), sentinels.data());
    for (auto texture : sentinels) {
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    }
    Require(glGetError() == GL_NO_ERROR, "foreign texture sentinels failed");
    Require(!renderer.Render(frame, egl.primary.identity, width, height),
            "foreign context rendered retained pixels");
    renderer.Close();
    Require(!renderer.Ready(), "foreign-current Close did not abandon cache context");
    for (auto texture : sentinels) {
        Require(glIsTexture(texture), "cache abandon deleted another context's GL texture");
    }
    glDeleteTextures(sentinels.size(), sentinels.data());
    egl.Current(egl.primary);
}
} // namespace

int main()
{
    EglFixture egl;
    QualityAndMovement(egl);
    PolicyBoundaries(egl);
    FloatRasterOrigins(egl);
    RepairThenFull(egl);
    ResourceEpochs(egl);
    TargetLifetimes(egl);
    BudgetAndChurn(egl);
    SameFrameRevisions(egl);
    FailedCaptureAttemptLimit(egl);
    ForeignContext(egl);
    std::cout << "Paint layer cache: exact disabled/cold/warm pixels, strict quality bypasses, "
                 "resources/targets/repair, bounded residency and context cleanup passed\n";
}
