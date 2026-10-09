#pragma once
#include "prism/runtime/dsl_typed_module.hpp"
#include <map>
#include <set>

namespace prism::runtime {
class TypedModuleBinder : public ExtensionValueResolver,
                          public GeometryValueResolver,
                          public DomainValueResolver {
public:
    TypedModuleBinder(ResolvedModuleLease, std::stop_token, ModuleBindingLimits);
    TypedModuleLease Build();
    std::optional<PropertyValue> Resolve(const SyntaxValue &,
                                         const ExtensionFieldDescriptor &) override;

    GeometryKey Declaration(const SyntaxNode &) override;
    std::optional<GeometryValue> Value(const SyntaxValue &,
                                       const GeometryFieldDescriptor &) override;
    std::optional<GeometryKey> Recipe(const SyntaxValue &) override;
    void Enter(const SyntaxNode &, std::size_t depth) override;
    DomainKey DomainDeclaration(const SyntaxNode &) override;
    std::optional<PropertyValue> DomainValue(const SyntaxValue &,
                                             const DomainFieldDescriptor &) override;
    void DomainReference(const SyntaxValue &, std::string_view name) override;
    void EnterDomain(const SyntaxNode &, std::size_t depth) override;

private:
    struct ExpectedValue {
        std::optional<ValueTypeKey> type;
        ValueContract contract;
        ValueTypeRole role{ValueTypeRole::Scalar};
    };

    ResolvedModuleLease graph_;
    TypedModuleIR ir_;
    std::stop_token stop_;
    DeclarationRef extension_owner_;
    DeclarationRef geometry_owner_;
    DeclarationRef domain_owner_;
    std::size_t geometry_depth_{};
    ModuleBindingLimits limits_;
    std::size_t nodes_{};
    std::size_t expressions_{};
    std::size_t literal_bytes_{};
    std::map<DeclarationRef, unsigned> constant_marks_;
    std::map<DeclarationRef, std::set<DeclarationRef>> calls_;

    [[noreturn]] void Fail(const DeclarationRef &, SourceSpan, std::string) const;
    void Check(std::size_t depth) const;
    void CountExpression();
    void CountText(std::string_view);
    void CopyExpression(const TypedExpression &);
    static DeclarationRef Ref(const ModuleSymbol &);
    const SyntaxDeclaration &Syntax(const DeclarationRef &) const;
    TypedDeclaration &Declaration(const DeclarationRef &);
    void Signatures();
    void Signature(const DeclarationRef &, const SyntaxDeclaration &);
    ExpectedValue ResolveType(const DeclarationRef &, const SyntaxName &) const;
    ExpectedValue Type(const ValueTypeKey &) const;
    ExpectedValue Property(const PropertyRef &) const;
    TypedExpression Expression(const DeclarationRef &, const SyntaxValue &, const ExpectedValue &,
                               bool constant, std::size_t depth);
    TypedExpression Literal(const DeclarationRef &, const PropertyValue &, SourceSpan,
                            const ExpectedValue &);
    void ValidateLiteral(const DeclarationRef &, const PropertyValue &, SourceSpan,
                         const ExpectedValue &) const;
    TypedExpression Reference(const DeclarationRef &, const SyntaxName &, const ExpectedValue &,
                              bool binding, bool constant, std::size_t depth);
    const TypedExpression &Constant(const DeclarationRef &, std::size_t depth);
    void Defaults();
    void BindDomain(TypedDeclaration &, const SyntaxNode &);
    TypedNode Node(const DeclarationRef &, const SyntaxNode &, std::size_t depth);
    void NativeArguments(const DeclarationRef &, TypedNode &, const SyntaxNode &,
                         const TypeDescriptor &);
    void BindExtension(const DeclarationRef &, TypedNode &, TypeId, const SyntaxModifier &,
                       ExtensionBinder &);
    void GeometryChildren(const DeclarationRef &, TypedNode &, const SyntaxNode &,
                          const TypeDescriptor &, std::size_t depth);
    void ComponentArguments(const DeclarationRef &, TypedNode &, const SyntaxNode &,
                            const DeclarationRef &, std::size_t depth);
    TypedExpression NodeList(const DeclarationRef &, const SyntaxValue::List &,
                             const ExpectedValue &, SourceSpan, std::size_t depth);
    void BindContent(const DeclarationRef &, TypedNode &, const SyntaxNode &,
                     const TypeDescriptor &, std::size_t depth);
    void BindProperty(const DeclarationRef &, TypedNode &, const PropertyRef &, const SyntaxValue &,
                      PropertyWriteSet &);
    void CheckCalls() const;
    std::size_t VisitCalls(const DeclarationRef &, std::map<DeclarationRef, unsigned> &,
                           std::map<DeclarationRef, std::size_t> &, std::size_t) const;
};
} // namespace prism::runtime
