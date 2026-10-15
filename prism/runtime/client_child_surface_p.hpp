#pragma once

#include "prism/platform/wayland_dialog.hpp"
#include "prism/platform/wayland_popup.hpp"
#include "prism/runtime/popup_surface.hpp"

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <utility>

namespace prism::sdk {
// One active child target. Popup and modal dialog share submission ownership,
// while each platform object keeps its actual Wayland role and lifecycle.
class ClientChildSurface {
public:
    void Select(runtime::ChildSurfaceKind kind) noexcept
    {
        kind_ = kind;
    }

    bool Open(platform::WaylandWindow &parent, const runtime::PopupSurfaceRequest &request,
              const std::string &app_id, const std::string &title)
    {
        if (kind_ == runtime::ChildSurfaceKind::Dialog) {
            return dialog_.Open(parent, app_id, title, int(request.desired_geometry.width),
                                int(request.desired_geometry.height));
        }
        return popup_.Open(parent, {request.anchor, request.desired_geometry, request.gap,
                                    request.horizontal_alignment, request.vertical_preference});
    }

    void Close() noexcept
    {
        if (kind_ == runtime::ChildSurfaceKind::Dialog) {
            dialog_.Close();
        } else {
            popup_.Close();
        }
    }

    platform::WaylandSurfaceTarget Target() const noexcept
    {
        return kind_ == runtime::ChildSurfaceKind::Dialog ? dialog_.Target() : popup_.Target();
    }

    platform::PixelSubmissionId LastPixelSubmission() const noexcept
    {
        return kind_ == runtime::ChildSurfaceKind::Dialog ? dialog_.LastPixelSubmission()
                                                          : popup_.LastPixelSubmission();
    }

    bool FrameCallbackPending() const noexcept
    {
        return kind_ == runtime::ChildSurfaceKind::Dialog ? dialog_.FrameCallbackPending()
                                                          : popup_.FrameCallbackPending();
    }

    bool SurfaceStatePending() const noexcept
    {
        return kind_ == runtime::ChildSurfaceKind::Dialog ? dialog_.SurfaceStatePending()
                                                          : popup_.SurfaceStatePending();
    }

    bool IsConfigured() const noexcept
    {
        return kind_ == runtime::ChildSurfaceKind::Dialog ? dialog_.IsConfigured()
                                                          : popup_.IsConfigured();
    }

    bool IsClosed() const noexcept
    {
        return kind_ == runtime::ChildSurfaceKind::Dialog ? dialog_.IsClosed() : popup_.IsClosed();
    }

    wl_surface *Surface() const noexcept
    {
        return kind_ == runtime::ChildSurfaceKind::Dialog ? dialog_.Surface() : popup_.Surface();
    }

    platform::WaylandSurfaceEffectCapabilities SurfaceEffectCapabilities() const noexcept
    {
        return kind_ == runtime::ChildSurfaceKind::Dialog ? dialog_.SurfaceEffectCapabilities()
                                                          : popup_.SurfaceEffectCapabilities();
    }

    const std::optional<platform::WaylandSurfaceConfigure> &Configure() const noexcept
    {
        return kind_ == runtime::ChildSurfaceKind::Dialog ? dialog_.Configure()
                                                          : popup_.Configure();
    }

    const std::optional<platform::WaylandSurfaceBufferLayout> &BufferLayout() const noexcept
    {
        return kind_ == runtime::ChildSurfaceKind::Dialog ? dialog_.BufferLayout()
                                                          : popup_.BufferLayout();
    }

    void SetEventHandler(std::function<void(const platform::WaylandSurfaceEvent &)> handler)
    {
        if (kind_ == runtime::ChildSurfaceKind::Dialog) {
            dialog_.SetEventHandler(std::move(handler));
        } else {
            popup_.SetEventHandler(std::move(handler));
        }
    }

    void SetInputHandler(std::function<void(const platform::WaylandSurfaceInput &)> handler)
    {
        if (kind_ == runtime::ChildSurfaceKind::Dialog) {
            dialog_.SetInputHandler(std::move(handler));
        } else {
            popup_.SetInputHandler(std::move(handler));
        }
    }

    void SetPresentationHandler(
        std::function<void(const platform::WaylandSurfacePresentation &)> handler)
    {
        if (kind_ == runtime::ChildSurfaceKind::Dialog) {
            dialog_.SetPresentationHandler(std::move(handler));
        } else {
            popup_.SetPresentationHandler(std::move(handler));
        }
    }

    void SetBeforeCloseHandler(std::function<void()> handler)
    {
        if (kind_ == runtime::ChildSurfaceKind::Dialog) {
            dialog_.SetBeforeCloseHandler(std::move(handler));
        } else {
            popup_.SetBeforeCloseHandler(std::move(handler));
        }
    }

    platform::SubmitResult SubmitPixels(const platform::WaylandSurfaceTarget &target,
                                        const std::function<bool()> &commit)
    {
        return kind_ == runtime::ChildSurfaceKind::Dialog ? dialog_.SubmitPixels(target, commit)
                                                          : popup_.SubmitPixels(target, commit);
    }

    platform::SubmitResult SubmitState(const platform::WaylandSurfaceTarget &target)
    {
        return kind_ == runtime::ChildSurfaceKind::Dialog ? dialog_.SubmitState(target)
                                                          : popup_.SubmitState(target);
    }

    bool SetBufferLayout(const platform::WaylandSurfaceBufferLayout &layout)
    {
        return kind_ == runtime::ChildSurfaceKind::Dialog ? dialog_.SetBufferLayout(layout)
                                                          : popup_.SetBufferLayout(layout);
    }

    bool SetInputRegions(const platform::WaylandSurfaceTarget &target,
                         std::span<const contracts::SurfaceInputRegion> regions)
    {
        return kind_ == runtime::ChildSurfaceKind::Dialog ? dialog_.SetInputRegions(target, regions)
                                                          : popup_.SetInputRegions(target, regions);
    }

    bool SetSurfaceEffects(const platform::WaylandSurfaceTarget &target,
                           std::span<const contracts::SurfaceEffectRegion> regions)
    {
        return kind_ == runtime::ChildSurfaceKind::Dialog
                   ? dialog_.SetSurfaceEffects(target, regions)
                   : popup_.SetSurfaceEffects(target, regions);
    }

    bool PresentationPending(platform::PixelSubmissionId submission) const noexcept
    {
        return kind_ == runtime::ChildSurfaceKind::Dialog ? dialog_.PresentationPending(submission)
                                                          : popup_.PresentationPending(submission);
    }

private:
    runtime::ChildSurfaceKind kind_{runtime::ChildSurfaceKind::Popup};
    platform::WaylandPopup popup_;
    platform::WaylandDialog dialog_;
};
} // namespace prism::sdk
