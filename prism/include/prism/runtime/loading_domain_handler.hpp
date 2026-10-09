#pragma once
#include "prism/runtime/domain_binder.hpp"
#include "prism/runtime/load_plan.hpp"

namespace prism::runtime {
// Pure authored definition; a trusted package root is supplied by the read boundary later.
struct LoadDefinition {
    std::filesystem::path layout_path;
    std::vector<LoadUnit> components;
    std::vector<LoadBinding> bindings;
};

class LoadingDomainHandler {
public:
    explicit LoadingDomainHandler(SourceOrigin);
    LoadDefinition Lower(const BoundDomain &) const;

private:
    SourceOrigin origin_;
    [[noreturn]] void Error(SourceSpan, std::string) const;
    const BoundDomainField &Get(const BoundDomain &, DomainFieldRole) const;
    const PropertyValue &Scalar(const BoundDomain &, DomainFieldRole) const;
    std::string Text(const BoundDomain &, DomainFieldRole) const;
    std::filesystem::path Path(const BoundDomain &, DomainFieldRole) const;
    LoadBinding Binding(const BoundDomain &) const;
    LoadUnit Component(const BoundDomain &) const;
    void Graph(const LoadDefinition &, const std::map<std::string, SourceSpan> &) const;
    void Visit(const LoadDefinition &, const LoadUnit &, std::map<std::string, unsigned> &,
               const std::map<std::string, SourceSpan> &) const;
};
} // namespace prism::runtime
