#include "prism/contracts/paint_content.hpp"
#include "prism/render_skia/gles_renderer.hpp"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <nlohmann/json.hpp>
#include <string>
#include <time.h>
#include <vector>

namespace {
using namespace prism;
constexpr int width = 1920;
constexpr int height = 1080;
constexpr const char *font = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf";

class Context {
public:
    Context()
    {
        const auto get = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
            eglGetProcAddress("eglGetPlatformDisplayEXT"));
        assert(get);
        display = get(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
        assert(display != EGL_NO_DISPLAY && eglInitialize(display, nullptr, nullptr));
        assert(eglBindAPI(EGL_OPENGL_ES_API));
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
                                     EGL_NONE};
        EGLConfig config{};
        EGLint count{};
        assert(eglChooseConfig(display, attributes, &config, 1, &count) && count == 1);
        const EGLint size[] = {EGL_WIDTH, width, EGL_HEIGHT, height, EGL_NONE};
        surface = eglCreatePbufferSurface(display, config, size);
        const EGLint client[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
        context = eglCreateContext(display, config, EGL_NO_CONTEXT, client);
        assert(surface != EGL_NO_SURFACE && context != EGL_NO_CONTEXT);
        assert(eglMakeCurrent(display, surface, surface, context));
        assert(glGetString(GL_RENDERER));
    }

    ~Context()
    {
        assert(eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT));
        assert(eglDestroyContext(display, context));
        assert(eglDestroySurface(display, surface));
        assert(eglTerminate(display));
    }

private:
    EGLDisplay display{EGL_NO_DISPLAY};
    EGLSurface surface{EGL_NO_SURFACE};
    EGLContext context{EGL_NO_CONTEXT};
};

std::uint64_t CpuNs()
{
    timespec time{};
    assert(clock_gettime(CLOCK_THREAD_CPUTIME_ID, &time) == 0);
    return std::uint64_t(time.tv_sec) * 1000000000 + time.tv_nsec;
}

struct Sample {
    double render_us{}, cpu_us{}, completion_us{};
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Sample, render_us, cpu_us, completion_us)

struct Run {
    std::string policy;
    unsigned round{};
    Sample cold;
    std::vector<Sample> warm;
    std::uint64_t builds{}, hits{}, resident_bytes{}, retired_bytes{}, peak_bytes{};
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Run, policy, round, cold, warm, builds, hits, resident_bytes,
                                   retired_bytes, peak_bytes)

struct Report {
    std::string renderer;
    std::string scope{"1920x1080 surfaceless V3D, identical time samples, render CPU/wall and "
                      "glFinish completion wall; neither pure GPU time nor KMS/display FPS"};
    int draws{}, glyphs{}, warm_frames{48};
    std::vector<Run> runs;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Report, renderer, scope, draws, glyphs, warm_frames, runs)

std::shared_ptr<const contracts::PaintContent> Content(contracts::PaintContentPool &pool)
{
    using namespace contracts;
    std::vector<DrawCommand> commands;
    commands.emplace_back(FillRoundedRect{{180, 130, 1440, 780}, 16, {30, 42, 62, 255}});
    for (unsigned i = 0; i < 160; ++i) {
        commands.emplace_back(FillRoundedRect{
            {200.0 + (i % 20) * 68, 160.0 + (i / 20) * 84, 62, 72}, 6, {65, 125, 175, 100}});
    }
    DrawGlyphRun text;
    text.font = {1};
    text.font_size = 18;
    text.color = {230, 235, 245, 240};
    for (unsigned row = 0; row < 32; ++row) {
        for (unsigned column = 0; column < 96; ++column) {
            text.glyphs.push_back({36 + column % 20, {205.0 + column * 14, 170.0 + row * 22}});
        }
    }
    commands.emplace_back(std::move(text));
    return pool.Publish(pool.Reserve(), std::move(commands));
}

contracts::DisplayList Frame(const std::shared_ptr<const contracts::PaintContent> &content,
                             unsigned tick)
{
    using namespace contracts;
    // Matched logical timeline values for both policies; sampling does not
    // depend on how quickly the renderer completes the preceding frame.
    const double alpha = .6 + .25 * std::sin(tick * .08);
    return {{1},
            tick + 1,
            {FillRect{{0, 0, width, height}, {17, 25, 37, 255}},
             PaintInstance{
                 content, {PushTransform{{1, 0, double(tick % 9), 0, 1, 0}}, PushOpacity{alpha}}}}};
}

Sample Render(render_skia::GlesRenderer &renderer, const contracts::DisplayList &frame)
{
    const auto begin = std::chrono::steady_clock::now();
    const auto cpu = CpuNs();
    assert(renderer.Render(frame, width, height));
    const auto cpu_end = CpuNs();
    const auto rendered = std::chrono::steady_clock::now();
    glFinish();
    const auto complete = std::chrono::steady_clock::now();
    assert(glGetError() == GL_NO_ERROR);
    return {std::chrono::duration<double, std::micro>(rendered - begin).count(),
            (cpu_end - cpu) / 1000.0,
            std::chrono::duration<double, std::micro>(complete - begin).count()};
}

Run Measure(const std::shared_ptr<const contracts::PaintContent> &content, bool cached,
            unsigned round)
{
    render_skia::GlesRendererOptions options;
    options.paint_cache.policy = cached ? render_skia::PaintCachePolicy::ExactIsolation
                                        : render_skia::PaintCachePolicy::Disabled;
    options.paint_cache.max_layer_bytes = options.paint_cache.budget_bytes;
    render_skia::GlesRenderer renderer(font, options);
    assert(renderer.Ready());
    Run result;
    result.policy = cached ? "exact-isolation" : "disabled";
    result.round = round;
    result.cold = Render(renderer, Frame(content, 0));
    for (unsigned i = 0; i < 8; ++i) {
        Render(renderer, Frame(content, i + 1));
    }
    for (unsigned i = 0; i < 48; ++i) {
        result.warm.push_back(Render(renderer, Frame(content, i + 9)));
    }
    const auto stats = renderer.GetRenderStats().paint_cache;
    result.builds = stats.builds;
    result.hits = stats.hits;
    result.resident_bytes = stats.resident_bytes;
    result.retired_bytes = stats.retired_bytes;
    result.peak_bytes = stats.peak_bytes;
    assert(!cached || (stats.builds == 1 && stats.hits == 56));
    renderer.Close();
    return result;
}
} // namespace

int main()
{
    Context context;
    contracts::PaintContentPool pool;
    const auto content = Content(pool);
    Report report;
    report.renderer = reinterpret_cast<const char *>(glGetString(GL_RENDERER));
    report.draws = 162;
    report.glyphs = 3072;
    for (unsigned round = 0; round < 3; ++round) {
        const bool first_cached = round % 2;
        report.runs.push_back(Measure(content, first_cached, round));
        report.runs.push_back(Measure(content, !first_cached, round));
    }
    std::cout << nlohmann::json(report).dump() << '\n';
}
