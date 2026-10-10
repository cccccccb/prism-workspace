#pragma once
#include "prism/runtime/dsl_component_preparation.hpp"
#include "prism/runtime/node_property_contract.hpp"
#include <map>

namespace prism::runtime {
class ExpandedComponentCompiler {
public:
    ExpandedComponentCompiler(ExpandedComponentLease, std::stop_token, ComponentPreparationLimits,
                              bool layout = false);
    PreparedComponent Run();
    PreparedLayout RunLayout();

private:
    PreparedNode Node(const ExpandedNode &, std::size_t depth, std::vector<std::size_t> &path,
                      bool placeholder = false, bool visual = false);
    void Slot(const ExpandedNode &, const TypeDescriptor &, const std::vector<std::size_t> &,
              bool placeholder, bool visual);
    void CheckPlaceholder(const ExpandedNode &, const TypeDescriptor &) const;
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
    bool layout_{};
    std::vector<PreparedSlot> slots_;
    std::size_t nodes_{};
    std::vector<PreparedImage> images_;
    std::map<ImageSourceKey, std::size_t> image_keys_;
    std::map<TypeId, std::shared_ptr<const NodePropertyContract>> contracts_;
};
} // namespace prism::runtime
