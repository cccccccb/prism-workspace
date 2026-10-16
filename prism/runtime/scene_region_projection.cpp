#include "scene_p.hpp"
#include "scene_region_p.hpp"
#include <stdexcept>

namespace prism::runtime {
const Scene &PreparedRegionTransaction::PreparedScene() const
{
    if (!Ready() || !candidate_) {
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

bool PreparedRegionTransaction::PrepareLayout(const Scene &owner, const BindingValues &values,
                                              std::string *diagnostic)
{
    try {
        const ShapingScope scope(*this, owner);
        return candidate_->ProjectPreparedLayout(values, diagnostic);
    } catch (const std::exception &error) {
        if (diagnostic) {
            *diagnostic = error.what();
        }
        return false;
    }
}

bool PreparedRegionTransaction::SetBinding(const Scene &owner, std::string_view name,
                                           const PropertyValue &value)
{
    const ShapingScope scope(*this, owner);
    return candidate_->SetBinding(name, value);
}

void PreparedRegionTransaction::ResolveLayout(const Scene &owner)
{
    const ShapingScope scope(*this, owner);
    candidate_->ResolveLayout();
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

void PreparedRegionTransaction::ImageReady(const Scene &owner, contracts::ResourceId id,
                                           contracts::LogicalSize size)
{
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
