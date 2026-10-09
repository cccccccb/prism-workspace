#include "client_application_p.hpp"
#include "fixtures/dsl_module_fixture.hpp"
#include "fixtures/png_bytes.hpp"
#include "prism/runtime/dsl_component_preparation.hpp"
#include "prism/runtime/load_plan.hpp"
#include <chrono>
#include <poll.h>

using namespace module_test;
using namespace prism;

namespace {
PreparedComponent Prepare(std::string name, std::string bytes = PngBytes())
{
    const std::string source = R"(import Prism.Controls as U;
import resource "./cover.png" as Art;
export document )" + name + R"( { U.Image(Art).width(40).height(40) })";
    ModuleIndexBuilder builder(StandardDslCatalog());
    builder.AddProvider(std::make_shared<const MemorySourceProvider>(
        SourceProviderId{"install"},
        std::map<std::string, std::string>{{"app/Main.prism", source},
                                           {"app/cover.png", std::move(bytes)}},
        "memory://install"));
    const ModuleEntryRequest entry{"Master", "Main.prism#" + name};
    const auto graph =
        ResolveModules(builder.Freeze(), {{"App"}, {"install"}, "app", {{"Prism.Controls"}}},
                       std::span(&entry, 1), Context());
    const auto typed = BindModule(graph);
    return PrepareExpandedComponent(ExpandComponent(typed, typed->Entries()[0].declaration));
}

runtime::UiInstallState Finish(sdk::ClientApplication &app, runtime::LoadDiagnostic &diagnostic)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    auto state = runtime::UiInstallState::Pending;
    while (state == runtime::UiInstallState::Pending &&
           std::chrono::steady_clock::now() < deadline) {
        state = app.AdvanceUiInstall({}, &diagnostic);
        if (state == runtime::UiInstallState::Pending) {
            pollfd fd{app.ResourceCompletionFd(), POLLIN, 0};
            assert(poll(&fd, 1, 2) >= 0);
        }
    }
    assert(state != runtime::UiInstallState::Pending);
    return state;
}

void CheckOwnerInstall()
{
    const auto one = Prepare("One");
    const auto two = Prepare("Two");
    assert(one.Images()[0].uri == two.Images()[0].uri &&
           one.Images()[0].Key() != two.Images()[0].Key());
    const auto plan = CompileLoadPlan(R"(Interface(layout:"layout.prism") {
        Component(id:"One",source:"one.prism",phase:"critical")
        Component(id:"Two",source:"two.prism",phase:"critical")
    })",
                                      {}, "/package");
    const auto layout =
        PrepareLayout(R"(HStack { Slot(component:"One") Slot(component:"Two") })", plan);
    const std::vector<PreparedUnit> units{{"One", one}, {"Two", two}};
    const auto composed = ComposeCritical(plan, layout, units);

    sdk::ClientConfig config;
    config.app_id = "typed-resource-install-fixture";
    config.font_path = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf";
    config.assets_root = "/deliberately-missing-resource-root";
    config.width = 200;
    config.height = 100;
    sdk::ClientApplication app(config);
    assert(app.FrontendReady());
    auto &impl = *app.impl_;
    // Exercise the real SDK install policy without opening Wayland or a render worker.
    impl.opened_once = true;
    assert(!impl.render_owner && !impl.worker_generation);
    const auto load = app.BeginUiLoad();
    runtime::LoadDiagnostic diagnostic;
    assert(app.PreloadImages(load, composed, &diagnostic));
    assert(impl.preloaded_images.size() == 2);
    const auto ids = impl.preloaded_images;
    assert(app.StartPreparedInstall(load, composed, &diagnostic));
    assert(impl.install->images.size() == 2);
    assert(Finish(app, diagnostic) == runtime::UiInstallState::Committed);
    assert(diagnostic.message.empty() && impl.installed_ui == load);
    assert(impl.scene_images == ids && impl.registered_images == ids);
    assert(impl.preloaded_images.empty());
    for (const auto id : ids) {
        assert(impl.resources.Get({id}) && impl.resources.Generation({id}));
    }

    auto *const original = impl.scene.get();
    const auto bad = Prepare("Bad", PngBytes().substr(0, 33));
    const auto bad_load = app.BeginUiLoad();
    assert(app.StartPreparedInstall(bad_load, bad, &diagnostic));
    assert(Finish(app, diagnostic) == runtime::UiInstallState::Failed);
    assert(impl.scene.get() == original && impl.scene_images == ids);
    assert(diagnostic.stage == runtime::LoadStage::ResourceLink);
    assert(diagnostic.span == bad.Images()[0].origin);
    assert(diagnostic.source.source_path == "memory://install/app/Main.prism");

    const auto empty = PrepareComponent("Text(\"Done\")");
    assert(impl.InstallScene(app.BeginUiLoad(), empty, &diagnostic));
    assert(impl.scene_images.empty() && impl.registered_images.empty());
    for (const auto id : ids) {
        assert(!impl.resources.Get({id}));
    }
    assert(!impl.failed && !impl.render_owner && !impl.worker_generation);
}
} // namespace

int main()
{
    CheckOwnerInstall();
    std::cout << "SDK typed resource preload, staged install, failure origin and release passed\n";
}
