#include "dsl_typed_module_p.hpp"
#include <utility>

namespace prism::runtime {
GeometryKey TypedModuleBinder::Declaration(const SyntaxNode &syntax)
{
    const auto symbol = graph_->Resolve(geometry_owner_.source, {syntax.name, syntax.name_span});
    if (symbol.kind != ModuleSymbolKind::Geometry) {
        Fail(geometry_owner_, syntax.name_span, "Expected a registered geometry declaration");
    }
    return symbol.geometry;
}

std::optional<GeometryKey> TypedModuleBinder::Recipe(const SyntaxValue &syntax)
{
    CountExpression();
    if (const auto *text = std::get_if<std::string>(&syntax.data)) {
        CountText(*text);
        return std::nullopt;
    }
    if (const auto *name = std::get_if<IdentifierValue>(&syntax.data)) {
        const auto symbol = graph_->Resolve(geometry_owner_.source, {name->name, syntax.span});
        if (symbol.kind != ModuleSymbolKind::Geometry) {
            Fail(geometry_owner_, syntax.span, "Recipe selector requires a registered identity");
        }
        return symbol.geometry;
    }
    return std::nullopt;
}

std::optional<GeometryValue> TypedModuleBinder::Value(const SyntaxValue &syntax,
                                                      const GeometryFieldDescriptor &field)
{
    const ExpectedValue expected{field.value_type, field.contract, ValueTypeRole::Scalar};
    if (const auto *text = std::get_if<std::string>(&syntax.data);
        text && text->starts_with('@') &&
        (field.contract.sources & SourceBit(ValueSource::Theme))) {
        CountExpression();
        CountText(std::string_view(*text).substr(1));
        return BoundThemeValue{text->substr(1), field.contract.type};
    }
    TypedExpression expression;
    if (const auto *text = std::get_if<std::string>(&syntax.data)) {
        CountExpression();
        expression = Literal(geometry_owner_, *text, syntax.span, expected);
    } else {
        expression = Expression(geometry_owner_, syntax, expected, true, 0);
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

void TypedModuleBinder::Enter(const SyntaxNode &, std::size_t depth)
{
    Check(geometry_depth_ + depth);
    if (++nodes_ > limits_.nodes) {
        throw ModuleError(ModuleErrorCode::Budget, "Typed geometry node budget exceeded");
    }
}

void TypedModuleBinder::GeometryChildren(const DeclarationRef &owner, TypedNode &node,
                                         const SyntaxNode &syntax, const TypeDescriptor &type,
                                         std::size_t depth)
{
    const auto *source = graph_->Source(owner.source);
    GeometryBinder binder(ir_.catalog_, {owner.module.value, source->source->uri, {}});
    for (const auto &child : syntax.children) {
        const auto symbol = graph_->Resolve(owner.source, {child.name, child.name_span});
        if (symbol.kind != ModuleSymbolKind::Geometry) {
            if (!type.allows_children) {
                Fail(owner, child.span, "Type cannot have children: " + type.name);
            }
            node.children.push_back(Node(owner, child, depth + 1));
            continue;
        }
        geometry_owner_ = owner;
        geometry_depth_ = depth + 1;
        try {
            node.geometry = binder.Bind(ir_.catalog_->Identity(type.key), child, *this);
        } catch (const LoadFailure &error) {
            Fail(owner, error.Diagnostic().span.value_or(child.span), error.Diagnostic().message);
        }
    }
    if (!node.geometry) {
        return;
    }
    bool generated = false;
    bool window_material = false;
    for (const auto &property : node.properties) {
        const auto slot = property.property.native_slot;
        generated = generated || slot == DslProperty::SliderPart || slot == DslProperty::ScrollPart;
        if (slot != DslProperty::Material) {
            continue;
        }
        const PropertyValue *value = std::get_if<PropertyValue>(&property.expression.value);
        if (const auto *constant = std::get_if<ConstantRef>(&property.expression.value)) {
            value = &constant->value;
        } else if (const auto *enumeration =
                       std::get_if<EnumValueRef>(&property.expression.value)) {
            value = &enumeration->value;
        }
        window_material = value && std::get<std::string>(*value) == "window";
    }
    try {
        binder.CheckUsage(generated, window_material, syntax.span);
    } catch (const LoadFailure &error) {
        Fail(owner, error.Diagnostic().span.value_or(syntax.span), error.Diagnostic().message);
    }
}
} // namespace prism::runtime
