#include "scene_p.hpp"
#include "scene_region_p.hpp"
#include <stdexcept>

namespace prism::runtime {
const Scene &PreparedRegionTransaction::PreparedScene() const
{
    if (!Ready() || !candidate_ || LayoutPending()) {
        throw std::logic_error("Region preparation is not ready");
    }
    return *candidate_;
}

void PreparedRegionTransaction::RequireOwner(const Scene &owner) const
{
    (void)PreparedScene();
    if (!owner.IsCurrent(*this)) {
        throw std::logic_error("Stale or foreign region projection");
    }
}

PreparedRegionTransaction::ShapingScope::ShapingScope(PreparedRegionTransaction &prepared,
                                                      const Scene &owner)
    : candidate_(const_cast<Scene &>(prepared.PreparedScene()))
{
    prepared.RequireOwner(owner);
    candidate_.shaper_ = owner.shaper_;
}

PreparedRegionTransaction::ShapingScope::~ShapingScope()
{
    candidate_.shaper_ = {};
}

bool PreparedRegionTransaction::LayoutPending() const noexcept
{
    return layout_preparation_ && layout_preparation_->phase != LayoutPreparation::Phase::Done;
}

bool PreparedRegionTransaction::LayoutReady() const noexcept
{
    return Ready() && layout_preparation_ && !LayoutPending() &&
           !Has(candidate_->dirty_, Dirty::Layout);
}

std::size_t PreparedRegionTransaction::CompletedWork() const noexcept
{
    return completed_work_;
}

void PreparedRegionTransaction::BeginLayout(const Scene &owner, const BindingValues &values)
{
    RequireMutable();
    const ShapingScope scope(*this, owner);
    auto preparation = std::make_unique<LayoutPreparation>();
    preparation->bindings = std::make_unique<Scene::BindingProjection>(values);
    layout_preparation_ = std::move(preparation);
}

bool PreparedRegionTransaction::AdvanceLayout(const Scene &owner, std::size_t max_work,
                                              std::chrono::steady_clock::time_point deadline)
{
    if (!Ready() || !candidate_ || !owner.IsCurrent(*this) || !layout_preparation_) {
        throw std::logic_error("Stale or unavailable layout preparation");
    }
    auto &layout = *layout_preparation_;
    using Phase = LayoutPreparation::Phase;
    try {
        while (LayoutPending() && max_work && std::chrono::steady_clock::now() < deadline) {
            switch (layout.phase) {
            case Phase::Bindings:
                if (candidate_->AdvanceBindingProjection(*layout.bindings)) {
                    layout.phase = Phase::Reconcile;
                }
                break;
            case Phase::Reconcile:
                candidate_->ReconcileOwnerModal();
                candidate_->ReconcilePopup();
                layout.style_time = candidate_->AnimationNowNs();
                layout.phase = Phase::Styles;
                break;
            case Phase::Styles:
                if (candidate_->state_styles_dirty_ && layout.cursor < candidate_->nodes_.size()) {
                    const auto *node = candidate_->nodes_[layout.cursor++];
                    if (node && !node->state_values.empty()) {
                        candidate_->ResolveNodeStateTargets(*candidate_->EditNode(node->id),
                                                            layout.style_time, true);
                    }
                } else {
                    candidate_->state_styles_dirty_ = false;
                    layout.cursor = 0;
                    layout.phase = Phase::Prepare;
                }
                break;
            case Phase::Prepare:
                if (!scene_detail::ValidSize(candidate_->viewport_)) {
                    throw std::logic_error("Measurement requires a valid Scene viewport");
                }
                if (candidate_->hit_geometry_dirty_) {
                    candidate_->PrepareInputGeometry();
                }
                if (!Has(candidate_->dirty_, Dirty::Layout)) {
                    layout.phase = Phase::Done;
                } else {
                    layout.snapshot.root = candidate_->root_->id;
                    if (candidate_->theme_) {
                        layout.snapshot.controls = ResolveControlStyle(*candidate_->theme_);
                    }
                    layout.snapshot.nodes.reserve(candidate_->nodes_.size());
                    layout.phase = Phase::Capture;
                }
                break;
            case Phase::Capture:
                if (layout.cursor < candidate_->nodes_.size()) {
                    layout.snapshot.nodes.push_back(candidate_->CaptureSnapshotNode(
                        layout.cursor++, Scene::SnapshotMode::ForLayout));
                } else {
                    candidate_->ApplyPopupScrollOffsets(layout.snapshot);
                    layout.work =
                        std::make_unique<LayoutWork>(layout.snapshot, candidate_->viewport_);
                    layout.cursor = 0;
                    layout.phase = Phase::Compute;
                }
                break;
            case Phase::Compute: {
                const auto before = layout.work->CompletedWork();
                if (layout.work->Advance(owner.shaper_, 1, deadline)) {
                    layout.phase = Phase::Apply;
                } else if (layout.work->CompletedWork() == before) {
                    return false;
                }
                break;
            }
            case Phase::Apply:
                if (layout.cursor < layout.snapshot.nodes.size()) {
                    candidate_->ApplyResolvedLayoutNode(layout.snapshot.nodes[layout.cursor++]);
                } else {
                    ++candidate_->layout_count_;
                    candidate_->input_dirty_ = true;
                    candidate_->dirty_ =
                        static_cast<Dirty>(static_cast<unsigned>(candidate_->dirty_) &
                                           ~static_cast<unsigned>(Dirty::Layout)) |
                        Dirty::Paint;
                    layout.phase = Phase::Done;
                }
                break;
            case Phase::Done:
                break;
            }
            ++completed_work_;
            --max_work;
        }
    } catch (...) {
        state_ = RegionPreparationState::Failed;
        throw;
    }
    return LayoutReady();
}

bool PreparedRegionTransaction::SetBinding(const Scene &owner, std::string_view name,
                                           const PropertyValue &value)
{
    RequireMutable();
    const ShapingScope scope(*this, owner);
    return candidate_->SetBinding(name, value);
}

std::optional<TextLayoutInfo>
PreparedRegionTransaction::TextLayoutInRegion(std::string_view region) const
{
    return PreparedScene().TextLayoutInRegion(region);
}

contracts::NodeId PreparedRegionTransaction::RegionId(std::string_view region) const
{
    return PreparedScene().RegionId(region);
}

bool PreparedRegionTransaction::RegionMounted(std::string_view region) const
{
    return PreparedScene().RegionMounted(region);
}

Dirty PreparedRegionTransaction::PendingDirty() const
{
    return PreparedScene().PendingDirty();
}

std::shared_ptr<const InputSnapshot>
PreparedRegionTransaction::CaptureInputSnapshot(const Scene &owner)
{
    const ShapingScope scope(*this, owner);
    return candidate_->CaptureInputSnapshot();
}

std::shared_ptr<const InputSnapshot>
PreparedRegionTransaction::CaptureLayoutGeometrySnapshot(const Scene &owner)
{
    const ShapingScope scope(*this, owner);
    return candidate_->CaptureLayoutGeometrySnapshot();
}

bool PreparedRegionTransaction::ScrollTo(const Scene &owner, contracts::NodeId id, double offset)
{
    RequireMutable();
    const ShapingScope scope(*this, owner);
    projected_scroll_.push_back(id);
    return candidate_->ScrollTo(id, offset);
}

void PreparedRegionTransaction::ImageReady(const Scene &owner, contracts::ResourceId id,
                                           contracts::LogicalSize size)
{
    RequireMutable();
    const ShapingScope scope(*this, owner);
    candidate_->ImageReady(id, size);
}

std::set<std::uint64_t> PreparedRegionTransaction::ReferencedImages() const
{
    std::set<std::uint64_t> result;
    for (const auto *node : PreparedScene().nodes_) {
        if (node && node->Content().image.value) {
            result.insert(node->Content().image.value);
        }
    }
    return result;
}
} // namespace prism::runtime
