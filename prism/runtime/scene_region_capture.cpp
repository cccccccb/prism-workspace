#include "scene_p.hpp"
#include "scene_region_p.hpp"
#include <algorithm>
#include <stdexcept>

namespace prism::runtime {
bool PreparedRegionTransaction::AdvanceValidationCapture(Scene &owner)
{
    auto &plan = *publication_validation_;
    if (plan.retained_slots.size() < owner.nodes_.size()) {
        plan.retained_slots.push_back(false);
        return false;
    }
    if (plan.capture.empty()) {
        return true;
    }
    auto &frame = plan.capture.back();
    const auto *live = owner.Find(frame.id);
    const auto *projected = candidate_->Find(frame.id);
    if (!live || !projected) {
        throw std::logic_error("Retained publication identity expired");
    }
    const bool replaced = std::any_of(updates_.begin(), updates_.end(), [live](const auto &update) {
        return update.region == live->Content().region;
    });
    if (!frame.entered) {
        frame.entered = true;
        plan.retained_slots[live->id.index] = true;
        plan.live_layout.push_back(live->layout);
        plan.pairs.emplace_back(nullptr, nullptr);
        plan.live.push_back({live->id, live->runtime.popup_anchor, live->runtime.popup_token,
                             live->layout.scroll_offset, live->Content().image,
                             live->Content().intrinsic_size, live->Content().image_ready});
        const bool image_changed =
            live->Content().image == projected->Content().image &&
            (live->Content().intrinsic_size != projected->Content().intrinsic_size ||
             live->Content().image_ready != projected->Content().image_ready);
        const bool retain_scroll = std::find(projected_scroll_.begin(), projected_scroll_.end(),
                                             live->id) != projected_scroll_.end();
        if (live->runtime.popup_token != projected->runtime.popup_token ||
            live->runtime.popup_anchor != projected->runtime.popup_anchor ||
            (!retain_scroll && live->layout.scroll_offset != projected->layout.scroll_offset) ||
            image_changed) {
            candidate_->Invalidate(Dirty::Layout | Dirty::Paint);
            candidate_->hit_geometry_dirty_ = true;
            candidate_->input_dirty_ = true;
            auto *editable = candidate_->EditNode(projected->id);
            editable->runtime.popup_token = live->runtime.popup_token;
            editable->runtime.popup_anchor = live->runtime.popup_anchor;
            if (!retain_scroll) {
                editable->layout.scroll_offset = live->layout.scroll_offset;
            }
            if (image_changed) {
                editable->EditContent().intrinsic_size = live->Content().intrinsic_size;
                editable->EditContent().image_ready = live->Content().image_ready;
            }
        }
        return false;
    }
    const auto &children = live->topology.Children();
    const auto &candidate_children = projected->topology.Children();
    if (!replaced && children.size() != candidate_children.size()) {
        throw std::invalid_argument("Candidate topology differs outside region");
    }
    if (!replaced && frame.child < children.size()) {
        const auto index = frame.child++;
        if (children[index] != candidate_children[index]) {
            throw std::invalid_argument("Candidate child identity differs outside region");
        }
        plan.capture.push_back({children[index]});
    } else {
        plan.capture.pop_back();
    }
    return false;
}
} // namespace prism::runtime
