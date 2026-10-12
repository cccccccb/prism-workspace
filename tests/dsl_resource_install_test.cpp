#include "client_application_p.hpp"
#include "fixtures/dsl_module_fixture.hpp"
#include "fixtures/png_bytes.hpp"
#include "prism/runtime/dsl_component_preparation.hpp"
#include "prism/runtime/load_plan.hpp"
#include <chrono>
#include <poll.h>
#include <sys/timerfd.h>
#include <thread>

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

struct UploadCompletion {
    sdk::ClientRenderBridge &bridge;
    runtime::ImageVersion version;

    void operator()() const
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        assert(bridge.render_events.TryPush(runtime::ImageUploadedEvent{version}) ==
               runtime::QueuePushResult::Accepted);
    }
};

void CheckUploadWait(bool cancel, bool queued)
{
    sdk::ClientConfig config;
    config.app_id = "upload-wait-fixture";
    config.font_path = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf";
    config.width = 200;
    config.height = 100;
    sdk::ClientApplication app(config);
    auto &impl = *app.impl_;
    impl.opened_once = true;
    runtime::LoadDiagnostic diagnostic;
    assert(
        impl.InstallScene(app.BeginUiLoad(), PrepareComponent("Text(\"Live UI\")"), &diagnostic));
    auto *const original = impl.scene.get();
    impl.ui_configure_count = 1;
    impl.ui_metrics = {{200, 100}, {200, 100}, 1};

    const auto load = app.BeginUiLoad();
    assert(app.StartPreparedInstall(load, Prepare("Waiting"), &diagnostic));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    while (!impl.install->registered) {
        assert(std::chrono::steady_clock::now() < deadline);
        assert(app.AdvanceUiInstall({}, &diagnostic) == runtime::UiInstallState::Pending);
        if (!impl.install->registered) {
            pollfd source{app.ResourceCompletionFd(), POLLIN, 0};
            assert(poll(&source, 1, 2) >= 0);
        }
    }
    const auto image = *impl.install->owned_images.begin();
    const auto generation = impl.resources.Generation({image});
    assert(generation && !app.UiInstallNeedsWork());

    app.BeginUiWorkTurn();
    const auto turns = app.GetUiInstallStats().turns;
    assert(app.AdvanceUiInstall({}, &diagnostic) == runtime::UiInstallState::Pending);
    assert(!impl.ui_work_turn_started && app.GetUiInstallStats().turns == turns);
    assert(impl.scene.get() == original);

    // A pending upload must honor a blocking owner wait and expose a caller's
    // control descriptor. No worker, Wayland connection or GPU is opened here.
    const int fd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    assert(fd >= 0);
    itimerspec timer{};
    timer.it_value.tv_nsec = 20000000;
    assert(timerfd_settime(fd, 0, &timer, nullptr) == 0);
    pollfd control{fd, POLLIN, 0};
    const auto before = app.GetOwnerWaitStats();
    assert(app.Pump(-1, std::span(&control, 1)));
    assert(control.revents & POLLIN);
    const auto after = app.GetOwnerWaitStats();
    assert(after.count == before.count + 1 &&
           after.zero_timeout_count == before.zero_timeout_count);
    std::uint64_t expirations{};
    assert(read(fd, &expirations, sizeof(expirations)) == sizeof(expirations) && expirations);
    close(fd);
    assert(app.EndUiWorkTurn());

    // A stale upload wakes the owner but cannot admit a different generation.
    assert(impl.bridge->render_events.TryPush(runtime::ImageUploadedEvent{
               {{image}, generation + 1}}) == runtime::QueuePushResult::Accepted);
    assert(app.Pump(0) && !app.UiInstallNeedsWork());
    if (cancel) {
        app.CancelUiLoad();
        assert(!app.UiInstallPending() && impl.scene.get() == original);
        assert(!impl.resources.Get({image}));
    }
    const runtime::ImageVersion version{{image}, generation};
    const int guard = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    assert(guard >= 0);
    timer.it_value = {2, 0};
    assert(timerfd_settime(guard, 0, &timer, nullptr) == 0);
    pollfd guard_source{guard, POLLIN, 0};
    const auto polls = app.GetOwnerWaitStats();
    if (queued) {
        assert(impl.bridge->render_events.TryPush(runtime::ImageUploadedEvent{version}) ==
               runtime::QueuePushResult::Accepted);
        assert(app.Pump(-1, std::span(&guard_source, 1)));
        assert(app.GetOwnerWaitStats().zero_timeout_count == polls.zero_timeout_count + 1);
    } else {
        std::jthread completion(UploadCompletion{*impl.bridge, version});
        assert(app.Pump(-1, std::span(&guard_source, 1)));
    }
    assert(!guard_source.revents);
    close(guard);
    if (cancel) {
        assert(!impl.uploaded_image_versions.contains(image));
        assert(impl.scene.get() == original);
    } else {
        assert(app.UiInstallNeedsWork());
        assert(Finish(app, diagnostic) == runtime::UiInstallState::Committed);
        assert(impl.installed_ui == load && impl.scene.get() != original);
    }
    assert(!impl.failed && !impl.render_owner && !impl.worker_generation);
}
} // namespace

int main()
{
    CheckOwnerInstall();
    CheckUploadWait(false, true);
    CheckUploadWait(false, false);
    CheckUploadWait(true, true);
    std::cout << "SDK typed resource preload, staged install, failure origin and release passed\n";
}
