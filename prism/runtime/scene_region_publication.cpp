#include "scene_p.hpp"
#include "scene_region_p.hpp"
#include <stdexcept>

namespace prism::runtime {
void PreparedRegionTransaction::PreparePublicationNode(Scene &owner)
{
    auto &plan = *publication_validation_;
    const auto id = plan.live[plan.cursor++].id;
    const auto *live = owner.Find(id);
    const auto *projected = candidate_->Find(id);
    if (!live || !projected || owner.node_owners_.at(id.index).get() != live) {
        throw std::logic_error("Retained region identity changed");
    }
    const auto *owned = candidate_->node_owners_.at(id.index).get();
    const auto *stored = owned                     ? owned
                         : candidate_->node_views_ ? candidate_->node_views_->Find(id)
                                                   : nullptr;
    if (stored != projected) {
        throw std::logic_error("Retained region storage changed");
    }
    if (&live->Content() == &projected->Content() && live->layout.SameAs(projected->layout) &&
        live->topology.SharesRecordWith(projected->topology) &&
        live->runtime.popup_token == projected->runtime.popup_token &&
        live->runtime.popup_anchor == projected->runtime.popup_anchor) {
        return;
    }

    auto *editable = candidate_->EditNode(id);
    if (&live->Content() != &editable->Content()) {
        owner.node_records_->Reserve(id);
        candidate_->node_records_->Reserve(id);
    }
    plan.changed.push_back(id);
    plan.changed_pairs.emplace_back(nullptr, nullptr);
}

void PreparedRegionTransaction::PreparePublicationSlots(Scene &owner)
{
    auto &plan = *publication_validation_;
    const auto index = plan.cursor++;
    if (index < plan.retained_slots.size() && plan.retained_slots[index]) {
        return;
    }
    if (index < owner.nodes_.size()) {
        if (const auto *node = owner.nodes_[index]) {
            owner.node_records_->Reserve(node->id);
            plan.removed.push_back(node->id);
            plan.removed_nodes.push_back(nullptr);
        }
    }
    if (index < candidate_->nodes_.size()) {
        if (const auto *node = candidate_->nodes_[index]) {
            const auto id = node->id;
            candidate_->EditNode(id);
            owner.node_records_->Reserve(id);
            plan.added.push_back(id);
            plan.added_nodes.push_back(nullptr);
        }
    }
}
} // namespace prism::runtime
