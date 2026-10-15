#include "prism/contracts/paint_content.hpp"
#include "prism/render_skia/gles_renderer.hpp"
#include "prism/render_skia/raster_renderer.hpp"
#include "prism/runtime/display_list_builder.hpp"
#include "support/paint_scene_fixture.hpp"
#include "support/reference_display_list_builder.hpp"
#include "support/subtree_paint_fixture.hpp"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <algorithm>
#include <cassert>
#include <iostream>
#include <vector>

namespace {
using namespace prism;
using namespace contracts;
constexpr int width = 192;
constexpr int height = 128;
constexpr WindowId window{1};
constexpr ResourceId font{1};
constexpr const char *font_path = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf";

class EglContext {
public:
    EglContext()
    {
        const auto get_display = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
            eglGetProcAddress("eglGetPlatformDisplayEXT"));
        assert(get_display);
        display_ = get_display(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
        assert(display_ != EGL_NO_DISPLAY && eglInitialize(display_, nullptr, nullptr));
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
        assert(eglChooseConfig(display_, attributes, &config, 1, &count) && count == 1);
        const EGLint surface_attributes[] = {EGL_WIDTH, width, EGL_HEIGHT, height, EGL_NONE};
        surface_ = eglCreatePbufferSurface(display_, config, surface_attributes);
        assert(surface_ != EGL_NO_SURFACE);
        const EGLint context_attributes[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
        context_ = eglCreateContext(display_, config, EGL_NO_CONTEXT, context_attributes);
        assert(context_ != EGL_NO_CONTEXT);
        assert(eglMakeCurrent(display_, surface_, surface_, context_));
        assert(glGetString(GL_RENDERER));
        std::cout << "Graph rendering GLES: " << glGetString(GL_RENDERER) << '\n';
    }

    ~EglContext()
    {
        assert(eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT));
        assert(eglDestroyContext(display_, context_));
        assert(eglDestroySurface(display_, surface_));
        assert(eglTerminate(display_));
    }

private:
    EGLDisplay display_{EGL_NO_DISPLAY};
    EGLSurface surface_{EGL_NO_SURFACE};
    EGLContext context_{EGL_NO_CONTEXT};
};

using Pixels = std::vector<std::uint8_t>;

Pixels ReadGpu()
{
    Pixels pixels(width * height * 4);
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    assert(glGetError() == GL_NO_ERROR);
    return pixels;
}

Pixels ReadCpu(render_skia::RasterRenderer &cpu, const DisplayList &list)
{
    Pixels pixels(width * height * 4);
    assert(cpu.Render(list, pixels.data(), width, height, width * 4));
    return pixels;
}

void Equivalent(render_skia::RasterRenderer &cpu, render_skia::GlesRenderer &gpu,
                const DisplayList &graph, const DisplayList &reference)
{
    // The reference producer is the independent pre-graph painter, not the
    // graph view flattened back into itself. Compare each backend to itself;
    // CPU/GPU antialiasing and Gaussian approximation need not match.
    const auto cpu_reference = ReadCpu(cpu, reference);
    assert(ReadCpu(cpu, graph) == cpu_reference);
    assert(gpu.Render(reference, width, height));
    const auto gpu_reference = ReadGpu();
    assert(gpu.Render(graph, width, height));
    assert(ReadGpu() == gpu_reference);
    assert(std::any_of(cpu_reference.begin(), cpu_reference.end(),
                       [](std::uint8_t value) { return value != 0; }));
}

void SceneCases(render_skia::RasterRenderer &cpu, render_skia::GlesRenderer &gpu)
{
    auto tree = test_support::PaintSceneFixture();
    Equivalent(cpu, gpu, runtime::DisplayListBuilder::Build(tree, window, font, 1),
               runtime::ReferenceDisplayListBuilder::Build(tree, window, font, 1));
    const NodeId task{3, 1};
    runtime::VisualPresentation owner;
    runtime::VisualPresentation panel;
    owner.opacity = .91;
    owner.scale_x = .97;
    owner.scale_y = .96;
    panel.opacity = .65;
    panel.scale_x = .85;
    panel.scale_y = .84;
    panel.rotate_x_degrees = -11;
    const auto presented = test_support::PresentedSubtreeTree(tree, task, panel, owner);
    const auto graph = runtime::DisplayListBuilder::Build(presented, window, font, 2);
    const auto reference = runtime::ReferenceDisplayListBuilder::Build(presented, window, font, 2);
    Equivalent(cpu, gpu, graph, reference);

    auto exported = runtime::DisplayListBuilder::CaptureSubtree(tree, task, font);
    auto raw_exported = runtime::ReferenceDisplayListBuilder::CaptureSubtree(tree, task, font);
    assert(exported && raw_exported);
    tree.nodes[3].visible = false;
    const auto body = runtime::DisplayListBuilder::Build(tree, window, font, 3);
    const auto raw_body = runtime::ReferenceDisplayListBuilder::Build(tree, window, font, 3);
    Equivalent(cpu, gpu, test_support::ComposeSubtreePaint(body, *exported, panel),
               test_support::ComposeSubtreePaint(raw_body, *raw_exported, panel));
}

void SharedInstances(render_skia::RasterRenderer &cpu, render_skia::GlesRenderer &gpu)
{
    PaintContentPool pool;
    const auto id = pool.Reserve();
    const std::vector<DrawCommand> leaf = {FillRect{{0, 0, 40, 40}, {230, 70, 95, 255}},
                                           FillRect{{20, 0, 40, 40}, {70, 180, 150, 255}}};
    const auto content = pool.Publish(id, leaf);
    DisplayList graph{window,
                      1,
                      {PaintInstance{content, {PushOpacity{.5}}},
                       PaintInstance{content, {PushTransform{{1, 0, 80, 0, 1, 50}}}}}};
    DisplayList reference{window, 1, {PushOpacity{.5}}};
    reference.commands.insert(reference.commands.end(), leaf.begin(), leaf.end());
    reference.commands.emplace_back(PopOpacity{});
    reference.commands.emplace_back(PushTransform{{1, 0, 80, 0, 1, 50}});
    reference.commands.insert(reference.commands.end(), leaf.begin(), leaf.end());
    reference.commands.emplace_back(PopTransform{});
    Equivalent(cpu, gpu, graph, reference);
    const auto pixels = ReadCpu(cpu, graph);
    assert(pixels[(20 * width + 30) * 4 + 3] == 128);
    assert(pixels[(70 * width + 110) * 4 + 3] == 255);
}

void StructuralRepair(render_skia::RasterRenderer &cpu, render_skia::GlesRenderer &gpu,
                      const DisplayList &before, const DisplayList &after)
{
    const auto damage = cpu.CompareDamage(&before, after, width, height, cpu.ResourceEpoch());
    assert(!damage.full && !damage.rects.empty());
    auto pixels = ReadCpu(cpu, before);
    assert(cpu.Render(after, pixels.data(), width, height, width * 4, damage));
    assert(pixels == ReadCpu(cpu, after));
    assert(gpu.Render(before, width, height));
    assert(gpu.Render(after, width, height, damage));
    const auto partial = ReadGpu();
    assert(gpu.Render(after, width, height));
    assert(ReadGpu() == partial);
}

void StructuralDamage(render_skia::RasterRenderer &cpu, render_skia::GlesRenderer &gpu)
{
    PaintContentPool pool;
    const auto a = pool.Publish(pool.Reserve(), {FillRect{{12, 12, 35, 35}, {255, 0, 0, 255}}});
    const auto b = pool.Publish(pool.Reserve(), {FillRect{{25, 25, 35, 35}, {0, 255, 0, 255}}});
    const auto c = pool.Publish(pool.Reserve(), {FillRect{{50, 30, 20, 20}, {0, 0, 255, 255}}});
    const DisplayList base{window, 1, {PaintInstance{a, {}}, PaintInstance{b, {}}}};
    const DisplayList inserted{
        window, 2, {PaintInstance{a, {}}, PaintInstance{c, {}}, PaintInstance{b, {}}}};
    StructuralRepair(cpu, gpu, base, inserted);
    StructuralRepair(cpu, gpu, inserted, base);
    const DisplayList reordered{window, 3, {PaintInstance{b, {}}, PaintInstance{a, {}}}};
    StructuralRepair(cpu, gpu, base, reordered);
    const DisplayList repeated{
        window, 4, {PaintInstance{a, {}}, PaintInstance{b, {}}, PaintInstance{a, {}}}};
    StructuralRepair(cpu, gpu, base, repeated);
    const DisplayList separate{
        window, 5, {PaintInstance{a, {PushOpacity{.5}}}, PaintInstance{b, {PushOpacity{.5}}}}};
    const DisplayList merged{
        window, 6, {PushOpacity{.5}, PaintInstance{a, {}}, PaintInstance{b, {}}, PopOpacity{}}};
    StructuralRepair(cpu, gpu, separate, merged);
    StructuralRepair(cpu, gpu, merged, separate);
    const DisplayList moved{
        window,
        7,
        {PaintInstance{a, {PushClipRect{{20, 20, 18, 18}}, PushTransform{{1, 0, 5, 0, 1, 3}}}},
         PaintInstance{b, {}}}};
    StructuralRepair(cpu, gpu, base, moved);
    StructuralRepair(cpu, gpu, moved, base);
}

void DamageAndResources(render_skia::RasterRenderer &cpu, render_skia::GlesRenderer &gpu)
{
    PaintContentPool pool;
    const auto id = pool.Reserve();
    std::vector<DrawCommand> leaf = {
        FillRect{{10, 10, 25, 25}, {230, 70, 95, 255}},
        DrawImage{{2}, {60, 10, 16, 16}, ImageFit::Fill},
        DrawGlyphRun{font, {{36, {90, 30}}}, {240, 245, 250, 255}, 20}};
    const auto old_content = pool.Publish(id, leaf);
    const DisplayList before{window, 1, {PaintInstance{old_content, {}}}};
    std::get<FillRect>(leaf.front()).color = {70, 180, 150, 255};
    const auto content = pool.Publish(id, leaf);
    const DisplayList after{window, 2, {PaintInstance{content, {}}}};
    assert(content->images == std::vector<ResourceId>{{2}});
    assert(content->fonts == std::vector<ResourceId>{font});
    const auto repair = cpu.CompareDamage(&before, after, width, height, cpu.ResourceEpoch());
    assert(!repair.full && !repair.rects.empty());

    auto partial = ReadCpu(cpu, before);
    assert(cpu.Render(after, partial.data(), width, height, width * 4, repair));
    assert(partial == ReadCpu(cpu, after));
    assert(gpu.Render(before, width, height));
    assert(gpu.Render(after, width, height, repair));
    const auto gpu_partial = ReadGpu();
    assert(gpu.Render(after, width, height));
    assert(ReadGpu() == gpu_partial);

    cpu.UnregisterImage({2});
    gpu.UnregisterImage({2});
    Pixels pixels(width * height * 4);
    assert(!cpu.Render(before, pixels.data(), width, height, width * 4));
    assert(!gpu.Render(before, width, height));
    DisplayList invalid{window, 3, {PaintInstance{}}};
    assert(!cpu.Render(invalid, pixels.data(), width, height, width * 4));
    assert(!gpu.Render(invalid, width, height));
}
} // namespace

int main()
{
    EglContext context;
    render_skia::RasterRenderer cpu(font_path);
    render_skia::GlesRenderer gpu(font_path);
    assert(cpu.Ready() && gpu.Ready());
    runtime::DecodedImage image{
        2, 2, {255, 60, 30, 255, 30, 170, 240, 255, 90, 200, 110, 255, 220, 190, 60, 255}};
    assert(cpu.RegisterImage({2}, image));
    assert(gpu.RegisterImage({2}, image));
    SceneCases(cpu, gpu);
    SharedInstances(cpu, gpu);
    StructuralDamage(cpu, gpu);
    DamageAndResources(cpu, gpu);
    gpu.Close();
    std::cout << "Graph/independent reference pixels exact per backend; retained composition, "
                 "shared instances, repair and deep resource validation passed\n";
}
