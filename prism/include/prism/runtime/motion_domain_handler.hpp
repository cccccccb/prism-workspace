#pragma once
#include "prism/contracts/motion.hpp"
#include "prism/runtime/domain_binder.hpp"
#include <optional>
#include <span>
#include <string>

namespace prism::runtime {
class MotionDomainHandler;

// Immutable prepared data, without Scene, resource handles or an animation clock.
class MotionDefinition {
public:
    const std::string &Id() const noexcept;
    const std::optional<std::string> &ExtendsId() const noexcept;
    BoundDomainLease Root() const;
    const SourceOrigin &Origin() const noexcept;
    const contracts::MotionSet &Value() const;
    std::uint64_t RetainedBytes() const noexcept;

private:
    std::string id_;
    std::optional<std::string> extends_id_;
    BoundDomainLease root_;
    CatalogLease catalog_;
    SourceOrigin origin_;
    contracts::MotionSet value_;
    friend class MotionDomainHandler;
};

class MotionDomainHandler {
public:
    explicit MotionDomainHandler(SourceOrigin);
    MotionDefinition Lower(BoundDomainLease, CatalogLease) const;
    contracts::MotionSet CompileChain(std::span<const MotionDefinition *const> chain) const;

private:
    SourceOrigin origin_;
};
} // namespace prism::runtime
