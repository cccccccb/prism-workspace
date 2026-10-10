#pragma once
#include "prism/compiler/error.hpp"
#include "prism/runtime/dsl_catalog.hpp"
#include "prism/runtime/dsl_syntax.hpp"
#include <cstdint>
#include <map>
#include <memory>
#include <string_view>
#include <variant>

namespace prism::runtime {
class DomainBindingError : public compiler::CompilerError {
public:
    using CompilerError::CompilerError;
};

struct DomainTokenReference {
    std::string name;
    ValueContract contract;
    std::optional<ValueTypeKey> value_type;
};

struct BoundDomainField {
    std::variant<PropertyValue, std::vector<PropertyValue>, DomainTokenReference> value;
    std::optional<unsigned> code;
    SourceSpan span;
};

struct BoundDomain {
    DomainKey key;
    DomainStrategy strategy;
    std::map<DomainFieldRole, BoundDomainField> fields;
    std::vector<BoundDomain> children;
    SourceSpan span;
};

using BoundDomainLease = std::shared_ptr<const BoundDomain>;
std::uint64_t BoundDomainRetainedBytes(const BoundDomain &) noexcept;

class DomainValueResolver {
public:
    virtual ~DomainValueResolver() = default;
    virtual DomainKey DomainDeclaration(const SyntaxNode &) = 0;
    virtual std::optional<PropertyValue> DomainValue(const SyntaxValue &,
                                                     const DomainFieldDescriptor &) = 0;
    virtual void EnterDomain(const SyntaxNode &, std::size_t depth);
    virtual void DomainReference(const SyntaxValue &, std::string_view name);
};

class LiteralDomainValues : public DomainValueResolver {
public:
    explicit LiteralDomainValues(CatalogLease);
    DomainKey DomainDeclaration(const SyntaxNode &) override;
    std::optional<PropertyValue> DomainValue(const SyntaxValue &,
                                             const DomainFieldDescriptor &) override;

private:
    CatalogLease catalog_;
};

struct DomainBindingLimits {
    std::size_t nodes{32768};
    std::size_t values{65536};
    std::size_t depth{64};
    std::size_t literal_bytes{8 * 1024 * 1024};
};

class DomainBinder {
public:
    DomainBinder(CatalogLease, SourceOrigin, DomainBindingLimits = {});
    BoundDomainLease Bind(const SyntaxNode &, DomainValueResolver &);

private:
    CatalogLease catalog_;
    SourceOrigin origin_;
    DomainBindingLimits limits_;
    std::size_t nodes_{};
    std::size_t values_{};
    std::size_t literal_bytes_{};
    using Arguments = std::map<DomainFieldRole, const SyntaxArgument *>;
    [[noreturn]] void Error(SourceSpan, std::string) const;
    BoundDomain Node(const SyntaxNode &, DomainValueResolver &, std::size_t depth,
                     const DomainDescriptor *parent);
    void Field(BoundDomain &, const DomainDescriptor &, DomainFieldRole, const Arguments &,
               DomainValueResolver &);
    BoundDomainField Scalar(const DomainFieldDescriptor &, const SyntaxValue &,
                            DomainValueResolver &);
};
} // namespace prism::runtime
