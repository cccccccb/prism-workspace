#include "dsl_typed_module_p.hpp"
#include <algorithm>

namespace prism::runtime {
namespace {
const PropertyValue *PureValue(const TypedExpression &expression)
{
    if (const auto *literal = std::get_if<PropertyValue>(&expression.value)) {
        return literal;
    }
    if (const auto *constant = std::get_if<ConstantRef>(&expression.value)) {
        return &constant->value;
    }
    if (const auto *enumeration = std::get_if<EnumValueRef>(&expression.value)) {
        return &enumeration->value;
    }
    return nullptr;
}
} // namespace

void TypedModuleBinder::CountExpression()
{
    if (++expressions_ > limits_.expressions) {
        throw ModuleError(ModuleErrorCode::Budget, "Expression/signature budget exceeded");
    }
}

void TypedModuleBinder::CountText(std::string_view text)
{
    if (text.size() > limits_.literal_bytes - literal_bytes_) {
        throw ModuleError(ModuleErrorCode::Budget, "Literal byte budget exceeded");
    }
    literal_bytes_ += text.size();
}

void TypedModuleBinder::CopyExpression(const TypedExpression &expression)
{
    Check(0);
    CountExpression();
    if (const auto *value = PureValue(expression)) {
        if (const auto *text = std::get_if<std::string>(value)) {
            CountText(*text);
        }
    } else if (const auto *theme = std::get_if<BoundThemeValue>(&expression.value)) {
        CountText(theme->name);
    }
}

void TypedModuleBinder::ValidateLiteral(const DeclarationRef &owner, const PropertyValue &value,
                                        SourceSpan span, const ExpectedValue &expected) const
{
    if (!(expected.contract.sources & SourceBit(ValueSource::Literal))) {
        Fail(owner, span, "Literal source is forbidden");
    }
    if (expected.contract.stored_type == StoredValueType::Resource) {
        Fail(owner, span,
             "Resource values require import resource; URI strings are not resource identities");
    } else if (!ValidPropertyValue(expected.contract, value)) {
        Fail(owner, span, "Literal does not satisfy the value contract");
    }
    if (expected.type) {
        const auto *type = ir_.catalog_->FindValueType(*expected.type);
        if (!type->members.empty() && std::none_of(type->members.begin(), type->members.end(),
                                                   [&value](const EnumMemberDescriptor &member) {
                                                       return member.value == value;
                                                   })) {
            Fail(owner, span, "Literal is not a registered enum value");
        }
    }
}

TypedExpression TypedModuleBinder::Literal(const DeclarationRef &owner, const PropertyValue &value,
                                           SourceSpan span, const ExpectedValue &expected)
{
    if (expected.role != ValueTypeRole::Scalar) {
        Fail(owner, span, "Expected compile-time Nodes value");
    }

    ValidateLiteral(owner, value, span, expected);
    if (const auto *text = std::get_if<std::string>(&value)) {
        CountText(*text);
    }

    return {expected.type, value, span};
}

TypedExpression TypedModuleBinder::Reference(const DeclarationRef &owner, const SyntaxName &name,
                                             const ExpectedValue &expected, bool binding,
                                             bool constant, std::size_t depth)
{
    if (binding) {
        if (constant) {
            Fail(owner, name.span, "Defaults/constants cannot capture bindings");
        }
        const auto &declaration = Declaration(owner);
        for (std::size_t i = 0; i < declaration.parameters.size(); ++i) {
            const auto &parameter = declaration.parameters[i];
            if (parameter.name != name.text) {
                continue;
            }
            const auto source = Type(parameter.type);
            if (source.role != expected.role ||
                (source.role == ValueTypeRole::Scalar &&
                 source.contract.stored_type != expected.contract.stored_type)) {
                Fail(owner, name.span, "Parameter/model type differs from target: " + name.text);
            }
            if (expected.type && !ir_.catalog_->FindValueType(*expected.type)->members.empty() &&
                expected.type != parameter.type) {
                Fail(owner, name.span, "Parameter/model enum identity differs from target");
            }
            if (declaration.kind == ModuleSymbolKind::Document) {
                if (!(expected.contract.sources & SourceBit(ValueSource::Model))) {
                    Fail(owner, name.span, "Model source is forbidden on this target");
                }
                return {parameter.type, ModelSlotRef{owner, i}, name.span};
            }
            return {parameter.type, ParameterRef{owner, i}, name.span};
        }
        Fail(owner, name.span, "Undeclared parameter/model slot: " + name.text);
    }

    const auto symbol = graph_->Resolve(owner.source, name);
    if (symbol.kind == ModuleSymbolKind::Resource) {
        if (expected.role != ValueTypeRole::Scalar ||
            expected.contract.stored_type != StoredValueType::Resource ||
            !expected.contract.resource ||
            !(expected.contract.sources & SourceBit(ValueSource::Literal))) {
            Fail(owner, name.span, "Resource cannot supply this value contract");
        }
        try {
            auto resource = ClassifyResource(symbol.resource->value, *expected.contract.resource);
            return {expected.type, BoundResourceValue{std::move(resource), symbol.resource->origin},
                    name.span};
        } catch (const std::exception &error) {
            Fail(owner, name.span, error.what());
        }
    }
    if (symbol.kind == ModuleSymbolKind::EnumMember) {
        const auto *type = ir_.catalog_->FindValueType(symbol.value_type);
        if (expected.type && !ir_.catalog_->FindValueType(*expected.type)->members.empty() &&
            expected.type != symbol.value_type) {
            Fail(owner, name.span, "Enum identity differs from target");
        }
        const auto &value = type->members.at(*symbol.enum_member).value;
        Literal(owner, value, name.span, expected);
        return {symbol.value_type, EnumValueRef{symbol.value_type, *symbol.enum_member, value},
                name.span};
    }
    if (symbol.kind != ModuleSymbolKind::Constant) {
        Fail(owner, name.span, "Expected constant or enum member: " + name.text);
    }
    const auto ref = Ref(symbol);
    const auto &value = Constant(ref, depth + 1);
    if (const auto *resource = std::get_if<BoundResourceValue>(&value.value)) {
        if (!expected.contract.resource ||
            !(expected.contract.sources & SourceBit(ValueSource::Literal)) ||
            !MatchesResource(resource->value, *expected.contract.resource)) {
            Fail(owner, name.span, "Resource constant violates target kind/media/budget");
        }
        return {value.type, *resource, name.span};
    }
    if (const auto *pure = PureValue(value)) {
        if (expected.type && !ir_.catalog_->FindValueType(*expected.type)->members.empty() &&
            expected.type != value.type) {
            Fail(owner, name.span, "Constant enum identity differs from target");
        }
        Literal(owner, *pure, name.span, expected);
        return {value.type, ConstantRef{ref, *pure}, name.span};
    }
    if (expected.role == ValueTypeRole::Nodes && std::holds_alternative<EmptyNodes>(value.value)) {
        return {value.type, EmptyNodes{}, name.span};
    }
    Fail(owner, name.span, "Constant cannot supply this target");
}

TypedExpression TypedModuleBinder::Expression(const DeclarationRef &owner,
                                              const SyntaxValue &syntax,
                                              const ExpectedValue &expected, bool constant,
                                              std::size_t depth)
{
    Check(depth);
    CountExpression();
    if (const auto *binding = std::get_if<BindingValue>(&syntax.data)) {
        return Reference(owner, {binding->name, syntax.span}, expected, true, constant, depth);
    }
    if (const auto *name = std::get_if<IdentifierValue>(&syntax.data)) {
        return Reference(owner, {name->name, syntax.span}, expected, false, constant, depth);
    }
    if (const auto *number = std::get_if<double>(&syntax.data)) {
        return Literal(owner, *number, syntax.span, expected);
    }
    if (const auto *boolean = std::get_if<bool>(&syntax.data)) {
        return Literal(owner, *boolean, syntax.span, expected);
    }
    if (const auto *text = std::get_if<std::string>(&syntax.data)) {
        if (text->starts_with('@')) {
            if (constant || text->size() == 1 ||
                !(expected.contract.sources & SourceBit(ValueSource::Theme))) {
                Fail(owner, syntax.span, "Theme source is forbidden in this expression");
            }
            CountText(std::string_view(*text).substr(1));
            return {expected.type, BoundThemeValue{text->substr(1), expected.contract.type},
                    syntax.span};
        }
        return Literal(owner, *text, syntax.span, expected);
    }
    if (const auto *color = std::get_if<ColorValue>(&syntax.data)) {
        const auto rgba = color->rgba;
        return Literal(owner,
                       contracts::Color{static_cast<std::uint8_t>(rgba >> 24),
                                        static_cast<std::uint8_t>(rgba >> 16),
                                        static_cast<std::uint8_t>(rgba >> 8),
                                        static_cast<std::uint8_t>(rgba)},
                       syntax.span, expected);
    }
    if (const auto *list = std::get_if<SyntaxValue::List>(&syntax.data);
        list && list->empty() && expected.role == ValueTypeRole::Nodes) {
        return {expected.type, EmptyNodes{}, syntax.span};
    }
    if (!constant && expected.role == ValueTypeRole::Nodes) {
        if (const auto *list = std::get_if<SyntaxValue::List>(&syntax.data)) {
            return NodeList(owner, *list, expected, syntax.span, depth + 1);
        }
    }
    Fail(owner, syntax.span,
         "Unsupported typed expression; node-list expansion/call-valued domains require D5/D4c");
}
} // namespace prism::runtime
