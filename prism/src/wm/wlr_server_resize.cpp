#include "wlr_server_internal.hpp"

namespace prism::wm {

void WlrServer::SubmitXdgSize(WlrXdgView *view)
{
    const int target_w = std::max(1, view->width);
    const int target_h = std::max(1, view->height - view->header_height);
    if (view->size_configure ||
        (view->configured_width == target_w && view->configured_height == target_h)) {
        return;
    }
    view->size_configure = wlr_xdg_toplevel_set_size(view->toplevel, target_w, target_h);
    view->configured_width = target_w;
    view->configured_height = target_h;
}

void WlrServer::HandleXdgCommit(WlrXdgView *view)
{
    if (view->toplevel->base->initial_commit) {
        RefreshDialogRelation(view);
    }
    const auto *surface = view->toplevel->base;
    if (surface->initial_commit) {
        view->size_configure = 0;
        view->configured_width = 0;
        view->configured_height = 0;
    } else if (view->size_configure && static_cast<std::int32_t>(surface->current.configure_serial -
                                                                 view->size_configure) >= 0) {
        // Acknowledgement alone is insufficient: only a surface commit consumes
        // a size target. Until then keep just the newest desired width/height.
        view->size_configure = 0;
    }

    if (view->managed) {
        const auto &state = view->toplevel->current;
        if (view->managed->GetMinimumWidth() != state.min_width ||
            view->managed->GetMinimumHeight() != state.min_height) {
            view->managed->SetMinimumSize(state.min_width, state.min_height);
            ++layout_constraints_generation_;
            InvalidateLayoutSnapshot();
            ArrangeXdgViews();
        }
    }

    if (view->dialog) {
        ArrangeXdgDialogs();
    } else {
        SubmitXdgSize(view);
    }
    UpdateCommittedGeometry(view);
}

} // namespace prism::wm
