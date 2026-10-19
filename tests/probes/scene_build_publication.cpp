#include "../../prism/runtime/scene_build_p.hpp"
#include "../../prism/runtime/scene_p.hpp"
#include <chrono>
#include <iostream>
#include <nlohmann/json.hpp>
#include <stdexcept>

using namespace prism;
using namespace prism::runtime;

namespace {
using Phase = Scene::BuildPreparation::Phase;

ShapedText Shape(std::string_view text, double size)
{
    ShapedText result;
    result.width = text.size() * size / 2;
    result.height = size;
    return result;
}

Blueprint Root()
{
    Blueprint root;
    root.kind = Kind::Box;
    Blueprint child;
    child.kind = Kind::Box;
    child.properties = {{DslProperty::Width, 100.0}, {DslProperty::Height, 100.0}};
    root.children.push_back(std::move(child));
    return root;
}

void AdvanceTo(Scene &scene, Phase phase)
{
    for (std::size_t i = 0; i < 10000; ++i) {
        if (scene.build_preparation_->phase == phase) {
            return;
        }
        if (scene.BuildReady()) {
            break;
        }
        scene.AdvanceBuild(1, std::chrono::steady_clock::time_point::max());
    }
    throw std::runtime_error("Build phase not reached within probe limit");
}

struct Report {
    double published_width{}, preparing_width{}, cancelled_width{};
    bool geometry_changed_before_ready{}, input_changed_before_ready{};
    bool generation_unchanged_before_ready{}, cancellation_restored_geometry{};
    double captured_width{}, late_requested_width{}, stale_result_width{};
    bool late_change_was_accepted{}, late_layout_dirty_was_cleared{};
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Report, published_width, preparing_width, cancelled_width,
                                   geometry_changed_before_ready, input_changed_before_ready,
                                   generation_unchanged_before_ready,
                                   cancellation_restored_geometry, captured_width,
                                   late_requested_width, stale_result_width,
                                   late_change_was_accepted, late_layout_dirty_was_cleared)

void ObservePublication(Report &report)
{
    Scene scene(Root(), Shape, {1});
    scene.SetViewport({800, 600});
    const auto node = scene.root_->topology.Children().at(0);
    if (!scene.Build({1})) {
        throw std::runtime_error("Missing initial pixels");
    }
    const auto input = scene.CaptureInputSnapshot();
    const auto generation = scene.Generation();
    report.published_width = scene.Bounds(node).width;
    if (report.published_width != 100) {
        throw std::runtime_error("Probe child must retain explicit width");
    }
    scene.SetProperty(node, DslProperty::Width, 200.0);

    scene.BeginBuild({1});
    AdvanceTo(scene, Phase::RenderStart);
    report.preparing_width = scene.Bounds(node).width;
    report.geometry_changed_before_ready =
        !scene.BuildReady() && report.preparing_width != report.published_width;
    report.input_changed_before_ready = !scene.BuildReady() && scene.input_snapshot_ != input;
    report.generation_unchanged_before_ready = scene.Generation() == generation;

    scene.build_preparation_.reset();
    report.cancelled_width = scene.Bounds(node).width;
    report.cancellation_restored_geometry = report.cancelled_width == report.published_width;
}

void ObserveLateMutation(Report &report)
{
    Scene scene(Root(), Shape, {1});
    scene.SetViewport({800, 600});
    const auto node = scene.root_->topology.Children().at(0);
    scene.Build({1});
    report.captured_width = 200;
    report.late_requested_width = 300;
    scene.SetProperty(node, DslProperty::Width, report.captured_width);
    scene.BeginBuild({1});
    AdvanceTo(scene, Phase::LayoutStart);

    report.late_change_was_accepted =
        scene.SetProperty(node, DslProperty::Width, report.late_requested_width);
    AdvanceTo(scene, Phase::Done);
    if (!scene.TakeBuild()) {
        throw std::runtime_error("Missing final pixels");
    }
    report.stale_result_width = scene.Bounds(node).width;
    report.late_layout_dirty_was_cleared = !Has(scene.PendingDirty(), Dirty::Layout);
}
} // namespace

int main()
{
    Report report;
    ObservePublication(report);
    ObserveLateMutation(report);
    // Observations describe the private API's current contract, not an expected
    // failure assertion or a claim that production currently yields mid-Build.
    std::cout << nlohmann::json(report).dump(2) << '\n';
}
