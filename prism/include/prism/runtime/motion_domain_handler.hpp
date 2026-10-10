#pragma once
#include "prism/contracts/motion.hpp"
#include "prism/runtime/domain_binder.hpp"

namespace prism::runtime {
class MotionDomainHandler;

// Immutable prepared data, without Scene, resource handles or an animation clock.
class MotionDefinition {
public:
    BoundDomainLease Root() const;
    const contracts::MotionSet &Value() const;
    std::uint64_t RetainedBytes() const noexcept;

private:
    BoundDomainLease root_;
    CatalogLease catalog_;
    contracts::MotionSet value_;
    friend class MotionDomainHandler;
};

class MotionDomainHandler {
public:
    explicit MotionDomainHandler(SourceOrigin);
    MotionDefinition Lower(BoundDomainLease, CatalogLease) const;

private:
    SourceOrigin origin_;
};
} // namespace prism::runtime
