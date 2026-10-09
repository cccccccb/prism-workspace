#pragma once
#include "prism/runtime/dsl_component_preparation.hpp"
#include "prism/runtime/node_property_contract.hpp"
#include <map>

namespace prism::runtime {
class ExpandedComponentCompiler {
public:
    ExpandedComponentCompiler(ExpandedComponentLease, std::stop_token, ComponentPreparationLimits);
    PreparedComponent Run();

private:
    PreparedNode Node(const ExpandedNode &, std::size_t depth);
    void Property(PreparedNode &, const ExpandedProperty &);
    void Extensions(PreparedNode &, const ExpandedNode &);
    std::shared_ptr<const NodePropertyContract> Contract(const TypeDescriptor &);
    std::shared_ptr<const ComponentModelContract> Models();
    std::shared_ptr<const ComponentTrace> Trace() const;
    RuntimeValueConstraint Constraint(const ValueTypeKey &) const;
    void PropertyObligations(const ExpandedNode &, ComponentModelContract &) const;
    void ChargeConstraint(const RuntimeValueConstraint &) const;
    mutable std::uint64_t constraint_bytes_{};
    const std::string &ModelName(const ModelSlotRef &) const;
    ComponentSource Source(SourceSpan) const;
    void Check(SourceSpan) const;
    void CountNode(SourceSpan, std::size_t depth);
    [[noreturn]] void Fail(SourceSpan, std::string, LoadStage = LoadStage::Semantic) const;

    ExpandedComponentLease expanded_;
    TypedModuleLease module_;
    CatalogLease catalog_;
    const TypedDeclaration *entry_{};
    std::stop_token stop_;
    ComponentPreparationLimits limits_;
    std::size_t nodes_{};
    std::vector<PreparedImage> images_;
    std::map<std::string, std::size_t, std::less<>> image_keys_;
    std::map<TypeId, std::shared_ptr<const NodePropertyContract>> contracts_;
};
} // namespace prism::runtime
