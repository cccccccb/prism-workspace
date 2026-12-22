#include "client_application_p.hpp"
#include "prism/runtime/owner_task_panel.hpp"

namespace prism::sdk {
contracts::ResourceId ClientApplication::Impl::RequestImage(std::set<std::uint64_t> &images,
                                                            const runtime::PreparedImage &image)
{
    auto &app = *this;
    ++app.requested_images;
    if (image.resource) {
        const auto id = app.resources.Request(image.resource);
        if (!id) {
            throw runtime::LoadFailure(runtime::ImageLinkDiagnostic(
                image, {}, "Image resource queue is full or source is invalid"));
        }
        images.insert(id.value);
        return id;
    }
    std::string path(image.uri);
    if (!app.config.assets_root.empty()) {
        const std::filesystem::path relative(path);
        if (relative.is_absolute() || path.find('\\') != std::string::npos) {
            throw std::invalid_argument("Invalid package image URI");
        }
        for (const auto &part : relative) {
            if (part == "..") {
                throw std::invalid_argument("Image traversal");
            }
        }
        const auto root = std::filesystem::canonical(app.config.assets_root);
        const auto resolved = std::filesystem::canonical(root / relative);
        auto a = root.begin(), b = resolved.begin();
        for (; a != root.end() && b != resolved.end() && *a == *b; ++a, ++b) {
        }
        if (a != root.end() || !std::filesystem::is_regular_file(resolved)) {
            throw std::invalid_argument("Image outside package assets");
        }
        path = resolved.string();
    } else if (!std::filesystem::exists(path)) {
        const auto development = std::filesystem::path("resources") / path;
        const auto installed =
            std::filesystem::canonical("/proc/self/exe").parent_path().parent_path() /
            "share/prism" / path;
        if (std::filesystem::exists(development)) {
            path = development.string();
        } else if (std::filesystem::exists(installed)) {
            path = installed.string();
        }
    }

    auto id = app.resources.Request(std::move(path));
    if (!id) {
        throw std::runtime_error("Image resource queue is full");
    }
    images.insert(id.value);
    return id;
}

void ClientApplication::Impl::SyncPendingFonts()
{
    auto pending = shaper.TakePendingFonts();
    for (auto &font : pending) {
        commands.RegisterFont(font.id, font.path, font.face_index);
        if (bridge) {
            runtime::RenderCommand registration(runtime::RegisterFontCommand{std::move(font)});
            (void)bridge->render_commands.TryPush(std::move(registration));
        }
    }
}

runtime::ShapedText ClientApplication::Impl::ShapeText(std::string_view text,
                                                       const contracts::FontSpec &spec)
{
    auto shaped = shaper.Shape(text, spec);
    SyncPendingFonts();
    return shaped;
}

bool ClientApplication::Impl::InstallScene(runtime::UiLoadId load,
                                           const runtime::PreparedComponent &prepared,
                                           runtime::LoadDiagnostic *diagnostic)
{
    auto &app = *this;

    if (!app.ui_load.Current(load) || app.closed || app.failed) {
        if (diagnostic) {
            *diagnostic = {runtime::LoadStage::Cancelled,
                           prepared ? prepared.Source() : runtime::ComponentSource{}, 0,
                           "UI load is cancelled, superseded or belongs to another frontend"};
        }
        return false;
    }
    if (app.install) {
        if (diagnostic) {
            *diagnostic = {runtime::LoadStage::Install,
                           prepared ? prepared.Source() : runtime::ComponentSource{}, 0,
                           "A staged UI installation is already pending"};
        }
        return false;
    }
    if (app.installed_ui == load) {
        if (diagnostic) {
            *diagnostic = {runtime::LoadStage::Install,
                           prepared ? prepared.Source() : runtime::ComponentSource{}, 0,
                           "UI load has already been installed"};
        }
        return false;
    }

    std::set<std::uint64_t> images;
    try {
        auto blueprint = runtime::LinkComponent(
            prepared, std::bind_front(&Impl::RequestImage, this, std::ref(images)));
        runtime::ValidateOwnerTaskApplication(blueprint);
        runtime::ValidateOwnerFeedbackApplication(blueprint);
        if (app.owner_task_panel_template || app.owner_feedback_panel_template) {
            blueprint = app.ComposeOwnerPanels(std::move(blueprint));
        }
        auto next = std::make_unique<runtime::Scene>(
            std::move(blueprint), std::bind_front(&Impl::ShapeText, this), app.shaper.FontId(),
            app.theme, app.binding_values);

        next->SetViewport(app.ui_configure_count
                              ? app.ui_metrics.logical_size
                              : contracts::LogicalSize{static_cast<double>(app.config.width),
                                                       static_cast<double>(app.config.height)});

        for (auto value : images) {
            const contracts::ResourceId id{value};
            if (app.resources.State(id) == runtime::ImageState::Failed) {
                throw std::runtime_error("Package image unavailable");
            }
            if (const auto *image = app.resources.Get(id)) {
                if (!app.RegisterImage(id) ||
                    !next->ImageReady(id, {static_cast<double>(image->width),
                                           static_cast<double>(image->height)})) {
                    throw std::runtime_error("Cached image registration failed");
                }
            }
        }

        auto bindings = app.binding_values;
        if ((app.owner_task_panel_template || app.owner_feedback_panel_template) &&
            (runtime::HasOwnerTaskPanel(*next) || runtime::HasOwnerFeedbackPanel(*next))) {
            for (const auto &[key, value] : app.OwnerPanelDefaults()) {
                bindings.insert_or_assign(key, value);
            }
        }

        std::string failure;
        if (!next->PrepareDetached(bindings, &failure)) {
            throw std::runtime_error(failure);
        }
        app.CommitScene(load, std::move(next), std::move(images));
    } catch (const runtime::LoadFailure &error) {
        for (auto value : images) {
            if (!app.scene_images.contains(value) && !app.preloaded_images.contains(value)) {
                app.DropImage({value});
            }
        }
        if (diagnostic) {
            *diagnostic = error.Diagnostic();
        }
        return false;
    } catch (const std::exception &error) {
        for (auto value : images) {
            if (!app.scene_images.contains(value) && !app.preloaded_images.contains(value)) {
                app.DropImage({value});
            }
        }
        if (diagnostic) {
            *diagnostic = {runtime::LoadStage::Install,
                           prepared ? prepared.Source() : runtime::ComponentSource{}, 0,
                           error.what()};
        }
        return false;
    }

    if (diagnostic) {
        *diagnostic = {};
    }
    return true;
}

void ClientApplication::Impl::LinkBlueprintImages(runtime::Blueprint &node,
                                                  std::set<std::uint64_t> &images)
{
    for (auto &prop : node.properties) {
        if (prop.id != runtime::DslProperty::Source) {
            continue;
        }

        if (const auto *uri = std::get_if<std::string>(&prop.value); uri && !uri->empty()) {
            runtime::PreparedImage req;
            req.uri = *uri;
            prop.value = RequestImage(images, req);
        }
    }

    for (auto &child : node.children) {
        LinkBlueprintImages(child, images);
    }
}

bool ClientApplication::Impl::InstallBlueprint(runtime::UiLoadId load, runtime::Blueprint blueprint,
                                               std::string *diagnostic)
{
    auto &app = *this;
    if (!app.ui_load.Current(load) || app.closed || app.failed || app.install) {
        if (diagnostic) {
            *diagnostic = "UI load is cancelled, superseded, or busy";
        }
        return false;
    }

    std::set<std::uint64_t> images;
    try {
        LinkBlueprintImages(blueprint, images);

        runtime::ValidateOwnerTaskApplication(blueprint);
        runtime::ValidateOwnerFeedbackApplication(blueprint);
        if (app.owner_task_panel_template || app.owner_feedback_panel_template) {
            blueprint = app.ComposeOwnerPanels(std::move(blueprint));
        }

        auto next = std::make_unique<runtime::Scene>(
            std::move(blueprint), std::bind_front(&Impl::ShapeText, this), app.shaper.FontId(),
            app.theme, app.binding_values);
        next->SetViewport(app.ui_configure_count
                              ? app.ui_metrics.logical_size
                              : contracts::LogicalSize{static_cast<double>(app.config.width),
                                                       static_cast<double>(app.config.height)});

        for (auto value : images) {
            const contracts::ResourceId id{value};
            if (app.resources.State(id) == runtime::ImageState::Failed) {
                throw std::runtime_error("Package image unavailable");
            }

            if (const auto *image = app.resources.Get(id)) {
                if (!app.RegisterImage(id) ||
                    !next->ImageReady(id, {static_cast<double>(image->width),
                                           static_cast<double>(image->height)})) {
                    throw std::runtime_error("Cached image registration failed");
                }
            }
        }

        auto bindings = app.binding_values;
        if ((app.owner_task_panel_template || app.owner_feedback_panel_template) &&
            (runtime::HasOwnerTaskPanel(*next) || runtime::HasOwnerFeedbackPanel(*next))) {
            for (const auto &[key, value] : app.OwnerPanelDefaults()) {
                bindings.insert_or_assign(key, value);
            }
        }

        std::string failure;
        if (!next->PrepareDetached(bindings, &failure)) {
            throw std::runtime_error(failure);
        }

        const std::string preserved_popup = app.scene ? app.scene->ActivePopupFor() : std::string{};
        const auto preserved_focus = app.scene ? app.scene->FocusedTextSnapshot()
                                               : std::optional<runtime::Scene::FocusedTextState>{};

        app.CommitScene(load, std::move(next), std::move(images));

        if (!preserved_popup.empty() && app.scene) {
            app.scene->OpenPopupByFor(preserved_popup, preserved_focus ? preserved_focus->seat : 0);
        }
        if (preserved_focus && !preserved_focus->action.empty() && app.scene) {
            app.scene->RestoreFocusedText(*preserved_focus);
        }
    } catch (const std::exception &error) {
        for (auto value : images) {
            if (!app.scene_images.contains(value) && !app.preloaded_images.contains(value)) {
                app.DropImage({value});
            }
        }

        if (diagnostic) {
            *diagnostic = error.what();
        }
        return false;
    }

    if (diagnostic) {
        diagnostic->clear();
    }
    return true;
}

bool ClientApplication::ApplyNodePatches(std::span<const runtime::NodePatch> patches)
{
    auto &app = *impl_;
    if (!app.opened_once || !app.scene || app.closed || app.failed || app.install) {
        return false;
    }
    if (patches.empty()) {
        return true;
    }
    if (!app.scene->ApplyNodePatches(patches)) {
        return false;
    }
    app.InvalidateQueuedFrame();
    app.QueueRenderUpdate(false);
    return true;
}

} // namespace prism::sdk
