#include "dsl_typed_module_p.hpp"

namespace prism::runtime {
DomainKey TypedModuleBinder::DomainDeclaration(const SyntaxNode &syntax)
{
    const auto symbol = graph_->Resolve(domain_owner_.source, {syntax.name, syntax.name_span});
    if (symbol.kind != ModuleSymbolKind::Domain) {
        Fail(domain_owner_, syntax.name_span, "Expected a registered domain declaration");
    }
    return symbol.domain;
}

std::optional<PropertyValue> TypedModuleBinder::DomainValue(const SyntaxValue &syntax,
                                                            const DomainFieldDescriptor &field)
{
    const ExpectedValue expected{field.value_type, field.contract, ValueTypeRole::Scalar};
    TypedExpression expression;
    if (const auto *text = std::get_if<std::string>(&syntax.data)) {
        CountExpression();
        expression = Literal(domain_owner_, *text, syntax.span, expected);
    } else {
        expression = Expression(domain_owner_, syntax, expected, true, 0);
    }
    if (const auto *value = std::get_if<PropertyValue>(&expression.value)) {
        return *value;
    }
    if (const auto *value = std::get_if<ConstantRef>(&expression.value)) {
        return value->value;
    }
    if (const auto *value = std::get_if<EnumValueRef>(&expression.value)) {
        return value->value;
    }
    return std::nullopt;
}

void TypedModuleBinder::DomainReference(const SyntaxValue &, std::string_view name)
{
    Check(0);
    CountExpression();
    CountText(name);
}

void TypedModuleBinder::EnterDomain(const SyntaxNode &, std::size_t depth)
{
    Check(depth);
    if (++nodes_ > limits_.nodes) {
        throw ModuleError(ModuleErrorCode::Budget, "Typed domain node budget exceeded");
    }
}

void TypedModuleBinder::BindDomain(TypedDeclaration &declaration, const SyntaxNode &syntax)
{
    if (declaration.kind != ModuleSymbolKind::Document || !declaration.parameters.empty()) {
        Fail(declaration.identity, syntax.span,
             "Domain roots require a document without Host models or component parameters");
    }
    domain_owner_ = declaration.identity;
    const auto *source = graph_->Source(domain_owner_.source);
    try {
        declaration.domain =
            DomainBinder(ir_.catalog_, source->document.origin).Bind(syntax, *this);
        switch (declaration.domain->strategy) {
        case DomainStrategy::LoadInterface:
            declaration.loading =
                LoadingDomainHandler(source->document.origin).Lower(*declaration.domain);
            break;
        case DomainStrategy::Theme:
            declaration.theme =
                ThemeDomainHandler(source->document.origin).Lower(declaration.domain, ir_.catalog_);
            break;
        case DomainStrategy::MotionSet:
            declaration.motion = MotionDomainHandler(source->document.origin)
                                     .Lower(declaration.domain, ir_.catalog_);
            break;
        default:
            Fail(domain_owner_, syntax.span, "No registered domain root handler");
        }
    } catch (const DomainBindingError &error) {
        Fail(domain_owner_, error.Span(), error.Message());
    }
}
} // namespace prism::runtime
