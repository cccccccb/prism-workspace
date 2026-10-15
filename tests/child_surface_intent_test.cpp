#include "child_surface_intent_p.hpp"

#include <cassert>

using namespace prism;

namespace {
runtime::PopupSurfaceRequest Request(runtime::ChildSurfaceKind kind)
{
    runtime::PopupSurfaceRequest request;
    request.kind = kind;
    request.scene = 11;
    request.popup_token = 7;
    request.active_node = {3, 1};
    request.parent_configure_generation = 4;
    request.parent_window_geometry = {0, 0, 640, 480};
    request.anchor = {200, 150, 240, 180};
    request.desired_geometry = {240, 180};
    return request;
}

void ActivationAndLiveContentKeepDialog()
{
    const auto original = Request(runtime::ChildSurfaceKind::Dialog);
    auto next = original;
    ++next.parent_configure_generation;
    ++next.scene_revision;
    ++next.pixels_revision;
    next.anchor.x += 20;
    next.anchor.y += 10;
    assert(sdk::SameChildSurfaceIntent(original, next));
    assert(sdk::ChildParentConfigureMatches(original, 5, {640, 480}));
    assert(!sdk::ChildParentConfigureMatches(original, 3, {640, 480}));
    assert(!sdk::ChildParentConfigureMatches(original, 0, {640, 480}));
    assert(!sdk::ChildParentConfigureMatches(original, 5, {800, 480}));
    assert(!sdk::ChildParentConfigureMatches(original, 5, {640, 600}));
    next.desired_geometry.width += 1;
    assert(!sdk::SameChildSurfaceIntent(original, next));
    next = original;
    ++next.popup_token;
    assert(!sdk::SameChildSurfaceIntent(original, next));
    next = original;
    next.parent_window_geometry.width += 1;
    assert(!sdk::SameChildSurfaceIntent(original, next));
}

void PopupPositioningRemainsConfigureBound()
{
    const auto original = Request(runtime::ChildSurfaceKind::Popup);
    auto next = original;
    ++next.parent_configure_generation;
    assert(!sdk::SameChildSurfaceIntent(original, next));
    assert(!sdk::ChildParentConfigureMatches(original, 5, {640, 480}));
    assert(sdk::ChildParentConfigureMatches(original, 4, {640, 480}));
    next = original;
    next.anchor.x += 1;
    assert(!sdk::SameChildSurfaceIntent(original, next));
    next = original;
    ++next.scene_revision;
    ++next.pixels_revision;
    assert(sdk::SameChildSurfaceIntent(original, next));
    next.kind = runtime::ChildSurfaceKind::Dialog;
    assert(!sdk::SameChildSurfaceIntent(original, next));
}
} // namespace

int main()
{
    ActivationAndLiveContentKeepDialog();
    PopupPositioningRemainsConfigureBound();
}
