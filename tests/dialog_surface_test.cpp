#include "../prism/runtime/popup_surface_p.hpp"
#include "prism/runtime/scene.hpp"
#include "support/paint_commands.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

using namespace prism;
using namespace prism::runtime;

namespace {
constexpr contracts::Color panel_color{32, 42, 65, 255};
constexpr contracts::InputSource pointer{1, 1, 1};
constexpr contracts::InputSource keyboard{1, 2, 1};

ShapedText Shape(std::string_view text, double font)
{
    ShapedText shaped{{}, text.size() * 6.0, font};
    for (std::size_t index = 0; index < text.size(); ++index) {
        shaped.glyphs.push_back(
            {std::uint32_t(static_cast<unsigned char>(text[index])), {index * 6.0, 0}});
    }
    return shaped;
}

Blueprint Box(double width = 0, double height = 0)
{
    Blueprint result;
    result.properties = {{DslProperty::Width, width}, {DslProperty::Height, height}};
    return result;
}

Blueprint Layout()
{
    auto root = Box();
    root.properties.push_back({DslProperty::Background, contracts::Color{15, 20, 30, 255}});
    auto outside = Box(80, 30);
    outside.kind = Kind::InteractionTarget;
    outside.properties.push_back({DslProperty::Action, std::string("outside")});
    root.children.push_back(std::move(outside));

    auto domain = Box();
    domain.region = "modal-domain";
    domain.properties.push_back({DslProperty::Justify, std::string("center")});
    auto panel = Box(240, 180);
    panel.kind = Kind::Column;
    panel.properties.push_back({DslProperty::Anchor, std::string("center")});
    panel.properties.push_back({DslProperty::Padding, 12.0});
    panel.properties.push_back({DslProperty::Background, panel_color});
    panel.properties.push_back({DslProperty::Radius, 8.0});
    panel.properties.push_back({DslProperty::ShadowBlur, 4.0});
    panel.properties.push_back({DslProperty::ShadowY, 4.0});
    panel.properties.push_back({DslProperty::ShadowColor, contracts::Color{0, 0, 0, 150}});
    auto editor = Box(0, 36);
    editor.kind = Kind::TextField;
    editor.properties.push_back({DslProperty::Action, std::string("edit")});
    editor.properties.push_back({DslProperty::Text, std::string("abcd")});
    editor.properties.push_back({DslProperty::Padding, 4.0});
    panel.children.push_back(std::move(editor));
    auto scroll = Box(0, 80);
    scroll.kind = Kind::ScrollView;
    auto flow = Box(0, 300);
    flow.kind = Kind::Column;
    auto item = Box(0, 30);
    item.kind = Kind::InteractionTarget;
    item.properties.push_back({DslProperty::Action, std::string("inside")});
    flow.children.push_back(std::move(item));
    scroll.children.push_back(std::move(flow));
    panel.children.push_back(std::move(scroll));
    domain.children.push_back(std::move(panel));
    root.children.push_back(std::move(domain));
    return root;
}

contracts::NodeId Action(const InputSnapshot &snapshot, std::string_view action)
{
    for (const auto &node : snapshot.nodes) {
        if (node.id && node.action == action) {
            return node.id;
        }
    }
    assert(false);
    return {};
}

bool HasPanel(const contracts::DisplayList &list)
{
    for (const auto &command : tests::ExpandedPaintCommands(list.commands)) {
        if (const auto *fill = std::get_if<contracts::FillRoundedRect>(&command);
            fill && fill->color == panel_color) {
            return true;
        }
    }
    return false;
}

std::size_t GlyphCount(const contracts::DisplayList &list)
{
    std::size_t result{};
    for (const auto &command : tests::ExpandedPaintCommands(list.commands)) {
        if (const auto *run = std::get_if<contracts::DrawGlyphRun>(&command)) {
            result += run->glyphs.size();
        }
    }
    return result;
}

struct Fixture {
    Scene scene;
    contracts::NodeId domain, editor, scroll;
    std::uint64_t token{};

    explicit Fixture(Blueprint layout = Layout(), contracts::LogicalSize size = {640, 480})
        : scene(std::move(layout), Shape)
    {
        assert(scene.SetViewport(size));
        assert(scene.Build({17}));
        domain = scene.RegionId("modal-domain");
        editor = Action(*scene.InputGeometry(), "edit");
        const auto inside = Action(*scene.InputGeometry(), "inside");
        scroll = scene.InputGeometry()->Find(scene.InputGeometry()->Find(inside)->parent)->parent;
        const auto modal = scene.BeginOwnerModal(domain, 1);
        assert(modal);
        token = *modal;
        assert(scene.Build({17}));
        scene.AcknowledgeComposite();
    }

    PopupSurfaceRequest Request()
    {
        const auto request = scene.CapturePopupSurfaceRequest(4);
        assert(request && request->kind == ChildSurfaceKind::Dialog);
        return *request;
    }

    PopupSurfacePlan Plan()
    {
        const auto request = Request();
        const auto prepared = scene.PreparePopupSurface(
            request,
            {4, 9, {0, 0, request.desired_geometry.width, request.desired_geometry.height}});
        assert(prepared);
        assert(prepared->prepared->layout == request.source->snapshot);
        const auto &source = request.source->snapshot->Get(request.active_node);
        assert(source.style.visible);
        assert(source.parent);
        assert(source.bounds == prepared->prepared->layout->Get(request.active_node).bounds);
        return *prepared;
    }
};

PopupSurfaceIdentity Identity(std::uint64_t sequence = 1)
{
    return {3, 51, 51, 9, sequence};
}

InteractionResult Button(Scene &scene, const PopupSurfacePlan &plan, contracts::LogicalPoint point,
                         contracts::ButtonState state)
{
    return scene.HandlePopupSurfaceInput(
        contracts::PointerButtonEvent{
            {17}, point, contracts::PointerButton::Primary, state, 0, 1, pointer, 42},
        Identity(), plan.input_snapshot);
}

void DialogGeometryAndAdoption()
{
    Fixture fixture;
    const auto request = fixture.Request();
    assert(request.popup_token == fixture.token &&
           request.popup_token == fixture.scene.NativeSurfaceToken());
    assert(fixture.scene.NativeSurfaceRoot() == fixture.domain && !fixture.scene.PopupToken());
    assert(request.active_node == fixture.domain && !request.trigger);
    assert(request.desired_geometry == contracts::LogicalSize(240, 180));
    assert(fixture.scene.Bounds(fixture.domain) == contracts::LogicalRect(0, 0, 640, 480));
    const auto plan = fixture.Plan();
    assert(plan.buffer_size.width < 640 && plan.buffer_size.height < 480);
    assert(plan.input_snapshot->popup_token == fixture.scene.PopupToken());
    assert(plan.input_snapshot->owner_modal_epoch == fixture.scene.OwnerModalEpoch());
    assert(!plan.input_snapshot->scene && HasPanel(*plan.display_list));
    assert(GlyphCount(*plan.display_list) == 4);
    const auto body = fixture.scene.Bounds(fixture.editor);
    const auto local = plan.input_snapshot->Find(fixture.editor)->bounds;
    assert(local.x == body.x - plan.surface_origin.x && local.y == body.y - plan.surface_origin.y);
    assert(local.width == body.width && local.height == body.height);
    std::string diagnostic;
    assert(!fixture.scene.PreparePopupSurface(request, {4, 9, {0, 0, 239, 180}}, &diagnostic));
    assert(!diagnostic.empty() && !fixture.scene.HasPopupSurfaceAdoption());

    const auto point = contracts::LogicalPoint{local.x + 16, local.y + 8};
    assert(!Button(fixture.scene, plan, point, contracts::ButtonState::Pressed).changed);
    assert(!fixture.scene.ApplyInputSnapshot(plan.input_snapshot));
    assert(fixture.scene.AdoptPopupSurface(plan, Identity()));
    assert(fixture.scene.HasPopupSurfaceAdoption());
    const auto parent = fixture.scene.Build({17});
    assert(parent && !HasPanel(*parent));
    assert(!fixture.scene.InputGeometry()->Find(fixture.domain));
    assert(!fixture.scene.InputGeometry()->Find(fixture.editor));
    assert(!fixture.scene.HitTest({body.x + 16, body.y + 8}));
    Button(fixture.scene, plan, point, contracts::ButtonState::Pressed);
    Button(fixture.scene, plan, point, contracts::ButtonState::Released);
    const auto typed = fixture.scene.HandlePopupSurfaceInput(
        contracts::TextInputEvent{{17}, "X", 2, keyboard}, Identity(), plan.input_snapshot);
    assert(typed.text_edit && typed.text_edit->action == "edit" &&
           typed.text_edit->text == "abXcd");
    assert(fixture.scene.Build({17}));
    const auto updated = fixture.Plan();
    assert(GlyphCount(*updated.display_list) == 5);
    assert(fixture.scene.AdoptPopupSurface(updated, Identity(2)));
    assert(!fixture.scene.AdoptPopupSurface(plan, Identity()));
    assert(!fixture.scene
                .HandlePopupSurfaceInput(contracts::TextInputEvent{{17}, "old", 3, keyboard},
                                         Identity(), plan.input_snapshot)
                .text_edit);
    assert(fixture.scene.EndOwnerModal(fixture.token));
    assert(!fixture.scene.HasPopupSurfaceAdoption() && !fixture.scene.NativeSurfaceToken());
    assert(!fixture.scene.CapturePopupSurfaceRequest(4));
}

void ParentStateConfigureKeepsAdoptedDialog()
{
    Fixture fixture;
    const auto original = fixture.Plan();
    assert(fixture.scene.AdoptPopupSurface(original, Identity()));
    const auto root = fixture.scene.Build({17});
    assert(root && !HasPanel(*root));
    const auto request = fixture.scene.CapturePopupSurfaceRequest(5);
    assert(request && request->parent_configure_generation == 5);
    assert(fixture.scene.HasPopupSurfaceAdoption());
    assert(!fixture.scene.InputGeometry()->Find(fixture.domain));
    const auto rebound = fixture.scene.PreparePopupSurface(
        *request,
        {4, 9, {0, 0, request->desired_geometry.width, request->desired_geometry.height}});
    assert(rebound && rebound->input_snapshot->Find(fixture.editor)->bounds ==
                          original.input_snapshot->Find(fixture.editor)->bounds);
    assert(fixture.scene.AdoptPopupSurface(*rebound, Identity(2)));
    assert(fixture.scene.HasPopupSurfaceAdoption());
    assert(!fixture.scene.PreparePopupSurface(
        *request,
        {6, 9, {0, 0, request->desired_geometry.width, request->desired_geometry.height}}));
}

void ModalRefreshRetainsPixelsAndRevokesOldInput()
{
    Fixture fixture;
    const auto original = fixture.Plan();
    const auto native_token = fixture.scene.NativeSurfaceToken();
    assert(fixture.scene.AdoptPopupSurface(original, Identity()));
    fixture.scene.Build({17});
    const auto refreshed = fixture.scene.RefreshOwnerModal(fixture.token);
    assert(refreshed && *refreshed != fixture.token);
    assert(fixture.scene.OwnerModalToken() == *refreshed &&
           fixture.scene.NativeSurfaceToken() == native_token);
    assert(!fixture.scene.HasPopupSurfaceAdoption() && fixture.scene.HasPopupSurfacePresentation());
    const auto root = fixture.scene.Build({17});
    assert(root && !HasPanel(*root));
    assert(!fixture.scene.InputGeometry()->Find(fixture.domain));
    assert(!fixture.scene.AdoptPopupSurface(original, Identity(2)));
    assert(!fixture.scene
                .HandlePopupSurfaceInput(contracts::TextInputEvent{{17}, "stale", 2, keyboard},
                                         Identity(), original.input_snapshot)
                .text_edit);

    const auto fresh = fixture.Plan();
    assert(fresh.request.popup_token == original.request.popup_token &&
           fresh.request.active_node == original.request.active_node &&
           fresh.request.desired_geometry == original.request.desired_geometry);
    assert(fresh.input_snapshot->owner_modal_epoch != original.input_snapshot->owner_modal_epoch);
    // A metadata adoption is permitted only after the Host checks that these
    // unchanged commands still name the existing successful native pixels.
    assert(contracts::SamePaintCommands(fresh.display_list->commands,
                                        original.display_list->commands));
    assert(fixture.scene.AdoptPopupSurface(fresh, Identity(2)));
    assert(fixture.scene.HasPopupSurfaceAdoption());
    assert(fixture.scene.EndOwnerModal(*refreshed));
    fixture.scene.Build({17});
    const auto next = fixture.scene.BeginOwnerModal(fixture.domain, 1);
    assert(next && fixture.scene.NativeSurfaceToken() != native_token);
}

void DialogScrollAndRevoke()
{
    Fixture fixture;
    const auto initial = fixture.Plan();
    assert(fixture.scene.AdoptPopupSurface(initial, Identity()));
    fixture.scene.Build({17});
    assert(fixture.scene.ScrollTo(fixture.scroll, 20));
    assert(fixture.scene.Build({17}));
    const auto scrolled = fixture.Plan();
    assert(scrolled.request.desired_geometry == initial.request.desired_geometry);
    assert(scrolled.input_snapshot->Find(fixture.scroll)->scroll_offset == 20);
    assert(fixture.scene.AdoptPopupSurface(scrolled, Identity(2)));
    assert(fixture.scene.ScrollInfo(fixture.scroll)->offset == 20);
    assert(!fixture.scene.RevokePopupSurface(Identity()));
    assert(fixture.scene.RevokePopupSurface(Identity(2)));
    assert(!fixture.scene.HasPopupSurfaceAdoption());
    assert(fixture.scene.ScrollInfo(fixture.scroll)->offset == 20);
    const auto restored = fixture.scene.Build({17});
    assert(restored && HasPanel(*restored));
    assert(fixture.scene.InputGeometry()->Find(fixture.domain));
}

void Property(Blueprint &node, DslProperty property, PropertyValue value)
{
    const auto found = std::find_if(node.properties.begin(), node.properties.end(),
                                    [property](const auto &entry) { return entry.id == property; });
    if (found != node.properties.end()) {
        found->value = std::move(value);
    } else {
        node.properties.push_back({property, std::move(value)});
    }
}

Blueprint NarrowLayout()
{
    auto root = Layout();
    Property(root, DslProperty::Clip, true);
    Property(root, DslProperty::Radius, 18.0);
    auto &panel = root.children.back().children.front();
    Property(panel, DslProperty::Width, 600.0);
    Property(panel, DslProperty::Height, 360.0);
    Property(panel, DslProperty::ShadowBlur, 8.0);
    return root;
}

void DialogEscapesOwnerFrameClip()
{
    Fixture fixture(NarrowLayout(), {622, 900});
    const auto request = fixture.Request();
    assert(request.desired_geometry == contracts::LogicalSize(600, 360));
    const auto plan = fixture.Plan();
    assert(plan.buffer_size.width == 660 && plan.buffer_size.height == 420);
    assert(plan.surface_origin.x < 0 && plan.surface_origin.x + plan.buffer_size.width > 622);
    assert(plan.window_geometry.x == 30 && plan.window_geometry.width == 600);
    bool shadow{};
    for (const auto &command : tests::ExpandedPaintCommands(plan.display_list->commands)) {
        if (const auto *value = std::get_if<contracts::RoundedRectShadow>(&command);
            value && value->blur == 8 && !value->inset) {
            shadow = true;
            assert(value->bounds.width == 600 && value->bounds.height == 360);
        }
    }
    assert(shadow && HasPanel(*plan.display_list));
    const auto *editor = plan.input_snapshot->Find(fixture.editor);
    assert(editor && plan.input_snapshot->owner_modal_epoch == fixture.token);
    const contracts::LogicalPoint point{editor->bounds.x + 16, editor->bounds.y + 8};

    assert(fixture.scene.AdoptPopupSurface(plan, Identity()));
    const auto root = fixture.scene.Build({17});
    assert(root && !HasPanel(*root));
    assert(!fixture.scene.InputGeometry()->Find(fixture.domain));
    assert(!fixture.scene.InputGeometry()->Find(fixture.editor));
    Button(fixture.scene, plan, point, contracts::ButtonState::Pressed);
    Button(fixture.scene, plan, point, contracts::ButtonState::Released);
    const auto typed = fixture.scene.HandlePopupSurfaceInput(
        contracts::TextInputEvent{{17}, "X", 2, keyboard}, Identity(), plan.input_snapshot);
    assert(typed.text_edit && typed.text_edit->action == "edit");
}

void RejectAncestor(Fixture &fixture, std::string_view reason)
{
    const auto request = fixture.Request();
    const auto input = fixture.scene.InputGeometry();
    std::string diagnostic;
    assert(!fixture.scene.PreparePopupSurface(
        request, {4, 9, {0, 0, request.desired_geometry.width, request.desired_geometry.height}},
        &diagnostic));
    assert(diagnostic.find(reason) != std::string::npos);
    assert(fixture.scene.InputGeometry() == input && !fixture.scene.HasPopupSurfaceAdoption());
}

void DialogRetainsContentAncestorGuards()
{
    auto middle = NarrowLayout();
    auto clip = Box();
    Property(clip, DslProperty::Clip, true);
    clip.children.push_back(std::move(middle.children.back()));
    middle.children.back() = std::move(clip);
    Fixture clipped(std::move(middle), {622, 900});
    RejectAncestor(clipped, "ancestor clipping");

    for (const auto presentation :
         std::array{VisualPresentation{.translate_x = 1.0}, VisualPresentation{.opacity = 0.9}}) {
        Fixture transformed(NarrowLayout(), {622, 900});
        auto request = transformed.Request();
        auto source = std::make_shared<PopupSurfaceSource>(*request.source);
        auto snapshot = std::make_shared<SceneSnapshot>(*source->snapshot);
        snapshot->Get(snapshot->root).presentation = presentation;
        source->snapshot = std::move(snapshot);
        request.source = std::move(source);
        // Root transforms have no DSL spelling. Exercise the prepared-value
        // guard without mutating the Scene's immutable published source.
        bool rejected{};
        try {
            PreparePopupSurfaceValues(
                request,
                {4, 9, {0, 0, request.desired_geometry.width, request.desired_geometry.height}},
                Shape, {});
        } catch (const std::invalid_argument &error) {
            rejected = std::string_view(error.what()).find("ancestor transforms") !=
                       std::string_view::npos;
        }
        assert(rejected && !transformed.scene.HasPopupSurfaceAdoption());
    }

    auto root = NarrowLayout();
    root.kind = Kind::ScrollView;
    auto domain = std::move(root.children.back());
    Property(domain, DslProperty::Width, 622.0);
    Property(domain, DslProperty::Height, 900.0);
    root.children.clear();
    root.children.push_back(std::move(domain));
    Fixture viewport(std::move(root), {622, 900});
    RejectAncestor(viewport, "ancestor clipping");
}

void PopupAndMenuRetainRootClip()
{
    for (const auto kind : {Kind::Popup, Kind::Menu}) {
        auto root = NarrowLayout();
        auto popup = Box(600, 360);
        popup.kind = kind;
        Property(popup, DslProperty::PopupFor, std::string("outside"));
        Property(popup, DslProperty::Background, panel_color);
        Property(popup, DslProperty::ShadowBlur, 8.0);
        Property(popup, DslProperty::ShadowColor, contracts::Color{0, 0, 0, 150});
        root.children.back() = std::move(popup);
        Scene scene(std::move(root), Shape);
        assert(scene.SetViewport({622, 900}) && scene.Build({17}));
        const auto anchor = Action(*scene.InputGeometry(), "outside");
        assert(scene.OpenPopup(anchor) && scene.Build({17}));
        const auto request = scene.CapturePopupSurfaceRequest(4);
        assert(request && request->kind == ChildSurfaceKind::Popup);
        std::string diagnostic;
        assert(!scene.PreparePopupSurface(*request, {4, 9, {11, 100, 600, 360}}, &diagnostic));
        assert(diagnostic.find("ancestor clipping") != std::string::npos);
        assert(!scene.HasPopupSurfaceAdoption() && scene.PopupToken());
    }
}
} // namespace

int main()
{
    DialogGeometryAndAdoption();
    DialogScrollAndRevoke();
    ParentStateConfigureKeepsAdoptedDialog();
    ModalRefreshRetainsPixelsAndRevokesOldInput();
    DialogEscapesOwnerFrameClip();
    DialogRetainsContentAncestorGuards();
    PopupAndMenuRetainRootClip();
}
