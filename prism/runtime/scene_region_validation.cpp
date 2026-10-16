#include "scene_p.hpp"
#include "scene_region_p.hpp"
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
    auto validation = std::make_unique<PublicationValidation>();
    validation->values = values;
    validation->viewport_valid = scene_detail::ValidSize(owner.viewport_);
    std::set<std::string> names;
    for (const auto &update : updates_) {
        names.insert(update.region);
    }
    Scene::RegionPairs pairs;
    owner.CollectMountPairs(*owner.root_, *candidate_, *candidate_->root_, names, pairs);
    for (const auto &[live, projected] : pairs) {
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
    if (!Ready() || !candidate_ || !owner.IsCurrent(*this) || !ValidationStarted(values) ||
        publication_validation_->phase != PublicationValidation::Phase::Done ||
        publication_validation_->candidate_revision != candidate_->transaction_revision_) {
        return false;
    }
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
        if (before != now) {
            return false;
        }
    }
    return true;
}

bool PreparedRegionTransaction::AdvanceValidation(const Scene &owner, std::size_t max_work,
                                                  std::chrono::steady_clock::time_point deadline)
{
    const ShapingScope scope(*this, owner);
    if (!publication_validation_) {
        throw std::logic_error("Publication validation has not started");
    }
    using Phase = PublicationValidation::Phase;
    auto &validation = *publication_validation_;
    try {
        while (validation.phase != Phase::Done && max_work &&
               std::chrono::steady_clock::now() < deadline) {
            switch (validation.phase) {
            case Phase::Build:
                validation.list = candidate_->Build({1});
                if (!validation.list || !validation.list->window) {
                    throw std::invalid_argument("Candidate display list is unavailable");
                }
                validation.phase = Phase::Expand;
                break;
            case Phase::Expand:
                validation.commands =
                    std::make_unique<contracts::PaintCommandView>(*validation.list);
                validation.numeric =
                    std::make_unique<contracts::PaintValidationWork>(*validation.commands);
                validation.phase = Phase::Commands;
                break;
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
                validation.candidate_revision = candidate_->transaction_revision_;
                validation.phase = Phase::Done;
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
