#include "scene_build_p.hpp"
#include "scene_p.hpp"
#include "scene_region_p.hpp"
#include <algorithm>
#include <stdexcept>

namespace prism::runtime {
void PreparedRegionTransaction::RequireMutable() const
{
    if (publication_validation_) {
        throw std::logic_error("Candidate is sealed for publication validation");
    }
}

bool PreparedRegionTransaction::ValidationStarted(const BindingValues &values) const noexcept
{
    return publication_validation_ && publication_validation_->values == values;
}

void PreparedRegionTransaction::BeginValidation(Scene &owner, const BindingValues &values)
{
    const ShapingScope scope(*this, owner);
    publication_validation_.reset();
    candidate_->build_preparation_.reset();
    auto validation = std::make_unique<PublicationValidation>();
    validation->values = values;
    validation->viewport_valid = scene_detail::ValidSize(owner.viewport_);
    std::set<std::string> names;
    for (const auto &update : updates_) {
        names.insert(update.region);
    }
    validation->retained_slots.resize(owner.nodes_.size());
    Scene::RegionPairs pairs;
    owner.CollectMountPairs(*owner.root_, *candidate_, *candidate_->root_, names, pairs);
    for (const auto &[live, projected] : pairs) {
        validation->retained_slots[live->id.index] = true;
        validation->live_layout.push_back(live->layout);
        validation->pairs.emplace_back(nullptr, nullptr);
        validation->live.push_back({live->id, live->runtime.popup_anchor, live->runtime.popup_token,
                                    live->layout.scroll_offset, live->Content().image,
                                    live->Content().intrinsic_size, live->Content().image_ready});
        const bool image_changed =
            live->Content().image == projected->Content().image &&
            (live->Content().intrinsic_size != projected->Content().intrinsic_size ||
             live->Content().image_ready != projected->Content().image_ready);
        if (live->runtime.popup_token != projected->runtime.popup_token ||
            live->runtime.popup_anchor != projected->runtime.popup_anchor ||
            live->layout.scroll_offset != projected->layout.scroll_offset || image_changed) {
            candidate_->Invalidate(Dirty::Layout | Dirty::Paint);
            candidate_->hit_geometry_dirty_ = true;
            candidate_->input_dirty_ = true;
            auto *editable = candidate_->EditNode(projected->id);
            editable->runtime.popup_token = live->runtime.popup_token;
            editable->runtime.popup_anchor = live->runtime.popup_anchor;
            editable->layout.scroll_offset = live->layout.scroll_offset;
            if (image_changed) {
                editable->EditContent().intrinsic_size = live->Content().intrinsic_size;
                editable->EditContent().image_ready = live->Content().image_ready;
            }
        }
    }
    owner.ProjectCandidateBindings(*candidate_, values);
    if (validation->viewport_valid) {
        candidate_->SetViewport(owner.viewport_);
        candidate_->dirty_ = candidate_->dirty_ | Dirty::Paint;
    } else {
        validation->phase = PublicationValidation::Phase::Metrics;
    }
    publication_validation_ = std::move(validation);
}

bool PreparedRegionTransaction::ValidationReady(const Scene &owner,
                                                const BindingValues &values) const
{
    if (!Ready() || !candidate_ || owner.RetirementPending() || !owner.IsCurrent(*this) ||
        !ValidationStarted(values) ||
        publication_validation_->phase != PublicationValidation::Phase::Done ||
        publication_validation_->candidate_revision != candidate_->transaction_revision_) {
        return false;
    }
    std::size_t index = 0;
    for (const auto &before : publication_validation_->live) {
        const auto *live = owner.Find(before.id);
        if (!live) {
            return false;
        }
        const PublicationValidation::LiveState now{live->id,
                                                   live->runtime.popup_anchor,
                                                   live->runtime.popup_token,
                                                   live->layout.scroll_offset,
                                                   live->Content().image,
                                                   live->Content().intrinsic_size,
                                                   live->Content().image_ready};
        if (before != now || !live->layout.SameAs(publication_validation_->live_layout[index++])) {
            return false;
        }
    }
    const auto &plan = *publication_validation_;
    for (const auto id : plan.changed) {
        const auto *live = owner.Find(id);
        const auto *projected = candidate_->Find(id);
        if (!live || !projected ||
            (&live->Content() != &projected->Content() &&
             (!owner.node_records_->IsReserved(id) ||
              !candidate_->node_records_->IsReserved(id)))) {
            return false;
        }
    }
    for (const auto &ids : {&plan.added, &plan.removed}) {
        for (const auto id : *ids) {
            if (!owner.node_records_->IsReserved(id)) {
                return false;
            }
        }
    }
    return true;
}

bool PreparedRegionTransaction::AdvanceValidation(Scene &owner, std::size_t max_work,
                                                  std::chrono::steady_clock::time_point deadline)
{
    const ShapingScope scope(*this, owner);
    if (!publication_validation_) {
        throw std::logic_error("Publication validation has not started");
    }
    const auto retired = owner.AdvanceRetirement(max_work, deadline);
    completed_work_ += retired;
    max_work -= retired;
    if (owner.RetirementPending()) {
        return false;
    }
    using Phase = PublicationValidation::Phase;
    auto &validation = *publication_validation_;
    try {
        while (validation.phase != Phase::Done && max_work &&
               std::chrono::steady_clock::now() < deadline) {
            switch (validation.phase) {
            case Phase::Build: {
                if (!candidate_->build_preparation_) {
                    candidate_->BeginBuild({1});
                }
                const auto used = candidate_->AdvanceBuild(max_work, deadline);
                completed_work_ += used;
                max_work -= used;
                if (!candidate_->BuildReady()) {
                    return false;
                }
                validation.list = candidate_->TakeBuild();
                if (!validation.list || !validation.list->window) {
                    throw std::invalid_argument("Candidate display list is unavailable");
                }
                validation.expansion =
                    std::make_unique<contracts::PaintExpansionWork>(validation.list->commands);
                validation.phase = Phase::Expand;
                continue;
            }
            case Phase::Expand: {
                const auto before = validation.expansion->CompletedWork();
                const bool ready = validation.expansion->Advance(max_work, deadline);
                const auto used = validation.expansion->CompletedWork() - before;
                completed_work_ += used;
                max_work -= used;
                if (!ready) {
                    return false;
                }
                validation.commands =
                    std::make_unique<contracts::PaintCommandView>(validation.expansion->Take());
                validation.numeric =
                    std::make_unique<contracts::PaintValidationWork>(*validation.commands);
                validation.phase = Phase::Commands;
                continue;
            }
            case Phase::Commands: {
                const auto before = validation.numeric->CompletedWork();
                const bool ready = validation.numeric->Advance(max_work, deadline);
                const auto used = validation.numeric->CompletedWork() - before;
                completed_work_ += used;
                max_work -= used;
                if (!ready) {
                    return false;
                }
                validation.phase = Phase::Metrics;
                continue;
            }
            case Phase::Metrics:
                if (validation.cursor < candidate_->nodes_.size()) {
                    const auto *node = candidate_->nodes_[validation.cursor++];
                    if (node && validation.viewport_valid) {
                        candidate_->ValidateCandidateGeometry(*node);
                    } else if (node && candidate_->IsVisible(*node) &&
                               node->Content().style.backdrop_blur > 0) {
                        if (++validation.effects > 8) {
                            throw std::length_error("Surface effect region limit is 8");
                        }
                    }
                } else {
                    validation.phase = Phase::Effects;
                }
                break;
            case Phase::Effects:
                if (validation.viewport_valid) {
                    (void)candidate_->SurfaceEffects();
                }
                validation.phase = Phase::Input;
                break;
            case Phase::Input:
                if (validation.viewport_valid) {
                    (void)candidate_->InputRegions();
                }
                validation.cursor = 0;
                validation.phase = Phase::Retained;
                break;
            case Phase::Retained:
                if (validation.cursor < validation.live.size()) {
                    PreparePublicationNode(owner);
                } else {
                    validation.cursor = 0;
                    validation.phase = Phase::Replacements;
                }
                break;
            case Phase::Replacements:
                if (validation.cursor < updates_.size()) {
                    const auto &name = updates_[validation.cursor++].region;
                    const auto id = owner.regions_.at(name);
                    if (candidate_->regions_.at(name) != id) {
                        throw std::logic_error("Region boundary identity changed");
                    }
                    candidate_->EditNode(id);
                    validation.replacements.push_back(id);
                    validation.replacement_pairs.emplace_back(nullptr, nullptr);
                } else {
                    validation.cursor = 0;
                    validation.phase = Phase::Slots;
                }
                break;
            case Phase::Slots:
                if (validation.cursor < std::max(owner.nodes_.size(), candidate_->nodes_.size())) {
                    PreparePublicationSlots(owner);
                } else {
                    validation.candidate_revision = candidate_->transaction_revision_;
                    validation.phase = Phase::Done;
                }
                break;
            case Phase::Done:
                break;
            }
            ++completed_work_;
            --max_work;
        }
    } catch (...) {
        publication_validation_.reset();
        throw;
    }
    return validation.phase == Phase::Done;
}
} // namespace prism::runtime
