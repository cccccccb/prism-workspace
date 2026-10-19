#include "owner_task_preparation.hpp"
#pragma once

#include "../fixtures/resource_root.hpp"
#include "../fixtures/shared_panel.hpp"
#include "paint_commands.hpp"

#include "client_application_p.hpp"

#include "prism/contracts/display_list_validation.hpp"
#include "prism/runtime/owner_file_panel.hpp"
#include "prism/runtime/owner_task_panel.hpp"
#include "prism/theme/compiler.hpp"
#include "prism/theme/motion_compiler.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using namespace prism;

namespace {
const auto resource_root = tests::ResourceRoot();
constexpr contracts::WindowId window{1};

contracts::ThemeSnapshot TaskTheme(const std::filesystem::path &theme_root, std::string_view id,
                                   std::uint64_t generation = 0, std::string_view scheme = "dark")
{
    auto snapshot = theme::LoadTheme(theme_root, id, generation, scheme);
    return snapshot;
}

constexpr contracts::InputSource pointer{0, 1, 1};
constexpr std::string_view font_path = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf";
using Phase = runtime::TaskPresentationPhase;

sdk::ClientConfig Config()
{
    sdk::ClientConfig config;
    config.app_id = "task-paint-sdk-fixture";
    config.font_path = font_path;
    config.width = 640;
    config.height = 420;
    return config;
}

runtime::PreparedComponent Master()
{
    return runtime::PrepareComponent(R"(
Card(material:"window", padding:"@window_padding") {
    VStack(spacing:8) {
        Text($document, height:22, font:"@font_body", foreground:"@text")
        Button("Owner action", action:"owner", width:$owner_width, height:32)
        Card(flex:1)
    }
})");
}

contracts::OwnerTaskRequest Confirmation()
{
    contracts::OwnerTaskRequest request;
    request.request_id = 19;
    request.title = "Unsaved changes";
    request.message = "Save this document before closing?";
    request.choices = {{1, "Save", contracts::OwnerTaskChoiceRole::Primary},
                       {2, "Discard", contracts::OwnerTaskChoiceRole::Destructive}};
    assert(contracts::ValidateOwnerTaskRequest(request));
    return request;
}

contracts::OwnerTaskRequest SaveFile()
{
    contracts::OwnerTaskRequest request;
    request.request_id = 20;
    request.kind = contracts::OwnerTaskKind::SaveFile;
    request.title = "Save document";
    request.file = contracts::OwnerFileTaskOptions{"/tmp", "draft.txt", {}, false};
    assert(contracts::ValidateOwnerTaskRequest(request));
    return request;
}

runtime::OwnerFilePanelView FileView()
{
    runtime::OwnerFilePanelView view;
    view.title = "Save document";
    view.directory = "/tmp";
    view.filename = "draft.txt";
    view.status = "Choose a location";
    view.page_caption = "1 / 1";
    view.selected_caption = "/tmp/draft.txt";
    view.rows[0] = {"draft.txt", false, true};
    view.nav_enabled = true;
    view.submit_enabled = true;
    view.show_filename = true;
    return view;
}

// Real shared DSL, shaping, Scene builds and immutable FramePackets. Receipts
// are deliberately controlled: there is no Wayland connection or render worker.
// The optional raster comparison is CPU evidence, not native GPU presentation.
struct Fixture {
    sdk::ClientApplication app{Config()};
    std::uint64_t next_submission{};

    Fixture()
    {
        assert(app.FrontendReady());
        assert(app.ApplyTheme(TaskTheme(resource_root / "themes", "square", 1, "light")));
        assert(app.ConfigureOwnerTaskPanel(
            prism::tests::PrepareSharedPanel(resource_root / "ui/owner-task-panel.prism")));
        assert(app.ConfigureOwnerFilePanel(
            prism::tests::PrepareSharedPanel(resource_root / "ui/owner-file-panel.prism")));

        auto &impl = *app.impl_;
        impl.opened_once = true;
        impl.ui_configure_count = 1;
        impl.ui_metrics = {{640, 420}, {640, 420}, 1};
        impl.binding_values = {{"owner_width", 120.0},
                               {"document", std::string("Current document")}};
        Install();
        Submit(Current());
        assert(!impl.render_owner && !impl.worker_generation);
        impl.worker_generation = runtime::RenderWorkerGeneration{71};
    }

    ~Fixture()
    {
        app.impl_->worker_generation.reset();
    }

    runtime::Scene &Scene()
    {
        assert(app.impl_->scene);
        return *app.impl_->scene;
    }

    void Install()
    {
        const auto load = app.BeginUiLoad();
        runtime::LoadDiagnostic diagnostic;
        assert(app.impl_->InstallScene(load, Master(), &diagnostic));
        assert(diagnostic.message.empty());
        tests::FinishOwnerTaskPreparation(*app.impl_);
        app.impl_->PublishFramePacket();
    }

    std::shared_ptr<const runtime::FramePacket> Current()
    {
        tests::FinishOwnerTaskPreparation(*app.impl_);
        app.impl_->PublishFramePacket();
        const auto frame = app.impl_->queued_frame;
        assert(frame && frame->input_snapshot && frame->display_list);
        return frame;
    }

    void Submit(const std::shared_ptr<const runtime::FramePacket> &frame,
                bool metadata_prepared = true,
                runtime::SubmittedKind kind = runtime::SubmittedKind::Pixels)
    {
        contracts::ValidateDisplayList(*frame->display_list);
        runtime::SubmittedFrameEvent event;
        event.ui = frame->ui;
        event.frame_sequence = frame->sequence;
        event.frame = frame;
        event.kind = metadata_prepared ? kind : runtime::SubmittedKind::None;
        if (event.kind == runtime::SubmittedKind::Pixels) {
            event.submission = {++next_submission};
        }
        event.scene_revision = frame->scene_revision;
        event.pixels_revision = frame->pixels_revision;
        event.theme_generation = frame->theme_generation;
        event.metadata_prepared = metadata_prepared;
        app.impl_->HandleSubmitted(event);
        assert(!app.impl_->failed);
    }

    runtime::TaskIdentity Begin(bool file = false)
    {
        const auto identity = file ? app.BeginOwnerFileTask(SaveFile(), FileView())
                                   : app.BeginOwnerConfirmation(Confirmation());
        assert(identity && app.ActiveOwnerTask()->identity == identity);
        tests::FinishOwnerTaskPreparation(*app.impl_);
        assert(app.impl_->owner_task_scope && Scene().OwnerModalToken());
        assert(Current()->task_presentation);
        return *identity;
    }

    runtime::TaskPresentationState State()
    {
        const auto state = app.OwnerTaskPresentation();
        assert(state);
        return *state;
    }

    void Take(runtime::TaskIdentity identity, runtime::TaskOutcome outcome)
    {
        const auto terminal = app.TakeOwnerTaskTerminal();
        assert(terminal && terminal->identity == identity && terminal->outcome == outcome);
        assert(!app.ActiveOwnerTask() && !app.impl_->owner_task_scope &&
               !Scene().OwnerModalToken());
        assert(!app.TakeOwnerTaskTerminal());
    }

    void Resize()
    {
        auto &impl = *app.impl_;
        impl.HandleWindowEvent(contracts::ConfigureEvent{window,
                                                         {{500, 360}, {500, 360}, 1},
                                                         impl.ui_configure_count + 1},
                               Scene().InputGeometry());
        tests::FinishOwnerTaskPreparation(impl);
        impl.PublishFramePacket();
    }

    std::vector<std::uint8_t> Raster(const contracts::DisplayList &list)
    {
        std::vector<std::uint8_t> pixels(640 * 420 * 4);
        assert(app.impl_->commands.Render(list, pixels.data(), 640, 420, 640 * 4));
        return pixels;
    }
};

void AssertNoWindowProjection(const contracts::DisplayList &list)
{
    contracts::ValidateDisplayList(list);
    for (const auto &command : tests::ExpandedPaintCommands(list.commands)) {
        assert(!std::holds_alternative<contracts::PushProjectiveTransform>(command));
    }
}
} // namespace
