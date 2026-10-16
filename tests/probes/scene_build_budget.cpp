#include "../../prism/runtime/scene_build_p.hpp"
#include "../../prism/runtime/scene_p.hpp"
#include <array>
#include <chrono>
#include <iostream>
#include <nlohmann/json.hpp>

using namespace prism;
using namespace prism::runtime;

namespace {
ShapedText Shape(std::string_view text, double size)
{
    ShapedText shaped;
    shaped.width = text.size() * size / 2;
    shaped.height = size;
    for (std::size_t i = 0; i < text.size(); ++i) {
        shaped.glyphs.push_back({static_cast<std::uint32_t>(text[i]), {i * size / 2, size}});
    }
    return shaped;
}

struct Sample {
    std::size_t steps{};
    double total_us{}, max_us{};
};
} // namespace

int main()
{
    constexpr const char *names[] = {"start",          "capture",  "layout_start",
                                     "layout",         "contours", "attached_contours",
                                     "apply",          "floating", "input_geometry",
                                     "presentation",   "text",     "input_snapshot",
                                     "scroll_offsets", "scroll",   "slider",
                                     "render_start",   "render",   "paint_start",
                                     "paint",          "publish",  "done"};
    nlohmann::json report = nlohmann::json::array();
    for (std::size_t count : {64, 512, 2048}) {
        Blueprint root;
        root.kind = Kind::Box;
        for (std::size_t i = 0; i < count; ++i) {
            Blueprint text;
            text.kind = Kind::Text;
            text.properties = {{DslProperty::Text, std::string("Build probe text")},
                               {DslProperty::Height, 20.0}};
            root.children.push_back(std::move(text));
        }
        Scene scene(std::move(root), Shape, {1});
        scene.SetViewport({800, 600});
        scene.BeginBuild({1});
        std::array<Sample, std::size(names)> samples{};
        const auto start = std::chrono::steady_clock::now();
        while (!scene.BuildReady()) {
            const auto phase = static_cast<std::size_t>(scene.build_preparation_->phase);
            const auto before = std::chrono::steady_clock::now();
            scene.AdvanceBuild(1, std::chrono::steady_clock::time_point::max());
            const double us =
                std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - before)
                    .count();
            auto &sample = samples[phase];
            ++sample.steps;
            sample.total_us += us;
            sample.max_us = std::max(sample.max_us, us);
        }
        const auto result = scene.TakeBuild();
        if (!result) {
            return 1;
        }
        nlohmann::json phases = nlohmann::json::array();
        for (std::size_t i = 0; i < samples.size(); ++i) {
            phases.push_back({{"phase", names[i]},
                              {"steps", samples[i].steps},
                              {"total_us", samples[i].total_us},
                              {"max_step_us", samples[i].max_us}});
        }
        report.push_back({{"nodes", count + 1},
                          {"elapsed_us", std::chrono::duration<double, std::micro>(
                                             std::chrono::steady_clock::now() - start)
                                             .count()},
                          {"phases", phases}});
    }
    std::cout << report.dump(2) << '\n';
}
