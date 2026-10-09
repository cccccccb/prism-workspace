#include "dsl_typed_module_p.hpp"
#include <algorithm>

namespace prism::runtime {
void TypedModuleBinder::BindProperty(const DeclarationRef &owner, TypedNode &node,
                                     const PropertyRef &ref, const SyntaxValue &syntax,
                                     PropertyWriteSet &written)
{
    const auto *source = graph_->Source(owner.source);
    PropertyBinder binder(ir_.catalog_, {owner.module.value, source->source->uri, {}});
    if (!written.Insert(ref)) {
        Fail(owner, syntax.span, "Duplicate canonical property assignment");
    }

    auto value = Expression(owner, syntax, Property(ref), false, 0);
    const PropertyValue *literal = nullptr;
    if (const auto *plain = std::get_if<prism::runtime::PropertyValue>(&value.value)) {
        literal = plain;
    } else if (const auto *constant = std::get_if<ConstantRef>(&value.value)) {
        literal = &constant->value;
    } else if (const auto *enumeration = std::get_if<EnumValueRef>(&value.value)) {
        literal = &enumeration->value;
    }
    if (literal) {
        try {
            binder.Literal(ref, *literal, syntax.span, static_cast<int>(syntax.span.begin.line));
        } catch (const LoadFailure &error) {
            Fail(owner, syntax.span, error.Diagnostic().message);
        }
    }
    if (const auto *resource = std::get_if<BoundResourceValue>(&value.value)) {
        try {
            binder.CheckResource(ref, resource->value, syntax.span,
                                 static_cast<int>(syntax.span.begin.line));
        } catch (const LoadFailure &error) {
            Fail(owner, syntax.span, error.Diagnostic().message);
        }
    }

    node.properties.push_back({ref, std::move(value)});
}

void TypedModuleBinder::NativeArguments(const DeclarationRef &owner, TypedNode &node,
                                        const SyntaxNode &syntax, const TypeDescriptor &type)
{
    const auto *source = graph_->Source(owner.source);
    PropertyBinder binder(ir_.catalog_, {owner.module.value, source->source->uri, {}});
    const auto id = ir_.catalog_->Identity(type.key);
    PropertyWriteSet written;
    ExtensionBinder extensions(ir_.catalog_, {owner.module.value, source->source->uri, {}});
    std::size_t positional{};
    try {
        for (const auto &argument : syntax.arguments) {
            const auto ref = argument.name.empty()
                                 ? binder.Positional(id, positional++, argument.span, argument.line)
                                 : binder.Resolve(id, argument.name, argument.span, argument.line);
            BindProperty(owner, node, ref, argument.value, written);
        }
        for (const auto &modifier : syntax.modifiers) {
            if (!ir_.catalog_->FindProperty(id, modifier.name)) {
                BindExtension(owner, node, id, modifier, extensions);
                continue;
            }
            const auto ref = binder.Resolve(id, modifier.name, modifier.span, modifier.line);
            if (modifier.arguments.empty()) {
                const auto value = binder.ModifierDefault(ref);
                if (!value) {
                    Fail(owner, modifier.span, "Modifier requires a positional value");
                }
                if (!written.Insert(ref)) {
                    Fail(owner, modifier.span, "Duplicate canonical property assignment");
                }
                binder.Literal(ref, *value, modifier.span, modifier.line);
                CountExpression();
                node.properties.push_back(
                    {ref, Literal(owner, *value, modifier.span, Property(ref))});
            } else {
                if (modifier.arguments.size() != 1 || !modifier.arguments.front().name.empty()) {
                    Fail(owner, modifier.span, "Modifier requires one positional value");
                }
                BindProperty(owner, node, ref, modifier.arguments.front().value, written);
            }
        }

        binder.CheckRequired(id, written, syntax.span, syntax.line);
        for (const auto &key : type.properties) {
            const auto ref = binder.Resolve(id, key, syntax.span, syntax.line);
            if (written.Contains(ref)) {
                continue;
            }
            const auto &property = binder.Descriptor(ref);
            if (property.default_value) {
                CountExpression();
                node.properties.push_back(
                    {ref, Literal(owner, *property.default_value, syntax.span, Property(ref))});
            } else if (ref.native_slot == DslProperty::Spacing && type.default_spacing > 0) {
                CountExpression();
                node.properties.push_back(
                    {ref, Literal(owner, type.default_spacing, syntax.span, Property(ref))});
            }
        }
    } catch (const LoadFailure &error) {
        Fail(owner, error.Diagnostic().span.value_or(syntax.span), error.Diagnostic().message);
    }
}

void TypedModuleBinder::ComponentArguments(const DeclarationRef &owner, TypedNode &node,
                                           const SyntaxNode &syntax, const DeclarationRef &target,
                                           std::size_t depth)
{
    const auto &declaration = Declaration(target);
    const auto &parameters = declaration.parameters;
    std::set<std::size_t> written;
    std::size_t positional{};
    for (const auto &argument : syntax.arguments) {
        std::size_t index = positional;
        if (argument.name.empty()) {
            ++positional;
        } else {
            const auto found = std::find_if(
                parameters.begin(), parameters.end(),
                [&argument](const TypedParameter &p) { return p.name == argument.name; });
            index = static_cast<std::size_t>(found - parameters.begin());
        }
        if (index >= parameters.size()) {
            Fail(owner, argument.span, "Unknown/extra component parameter: " + argument.name);
        }
        if (!written.insert(index).second) {
            Fail(owner, argument.span, "Duplicate component parameter: " + parameters[index].name);
        }
        node.arguments.push_back(
            {{target, index},
             Expression(owner, argument.value, Type(parameters[index].type), false, depth + 1)});
    }

    if (syntax.has_child_block || !syntax.children.empty()) {
        const auto found =
            std::find_if(parameters.begin(), parameters.end(), [this](const auto &p) {
                return Type(p.type).role == ValueTypeRole::Nodes;
            });
        if (found == parameters.end()) {
            Fail(owner, syntax.span, "Component has no Nodes parameter for its child block");
        }
        const auto index = static_cast<std::size_t>(found - parameters.begin());
        if (!written.insert(index).second) {
            Fail(owner, syntax.span, "Child block duplicates Nodes argument");
        }
        CountExpression();
        TypedNodeList list{owner, {}};
        for (const auto &child : syntax.children) {
            list.nodes.push_back(Node(owner, child, depth + 1));
        }
        node.arguments.push_back(
            {{target, index},
             {found->type, std::make_shared<const TypedNodeList>(std::move(list)), syntax.span}});
    }

    for (std::size_t i = 0; i < parameters.size(); ++i) {
        if (written.contains(i)) {
            continue;
        }
        if (!parameters[i].default_value) {
            Fail(owner, syntax.span, "Missing component parameter: " + parameters[i].name);
        }
        CopyExpression(*parameters[i].default_value);
        node.arguments.push_back({{target, i}, *parameters[i].default_value});
    }

    std::sort(node.arguments.begin(), node.arguments.end(),
              [](const TypedArgument &a, const TypedArgument &b) {
                  return a.parameter.index < b.parameter.index;
              });
    if (!syntax.modifiers.empty()) {
        Fail(owner, syntax.span, "Component modifier lowering requires D5/D4c");
    }
}

TypedNode TypedModuleBinder::Node(const DeclarationRef &owner, const SyntaxNode &syntax,
                                  std::size_t depth)
{
    Check(depth);
    if (++nodes_ > limits_.nodes) {
        throw ModuleError(ModuleErrorCode::Budget, "Typed node budget exceeded");
    }
    const auto symbol = graph_->Resolve(owner.source, {syntax.name, syntax.name_span});
    TypedNode node;
    node.span = syntax.span;
    if (symbol.kind == ModuleSymbolKind::NativeType) {
        node.target = symbol.native_type;
        const auto *type = ir_.catalog_->FindType(symbol.native_type);
        if (type->lowering == TypeLowering::Content) {
            BindContent(owner, node, syntax, *type, depth);
        } else {
            NativeArguments(owner, node, syntax, *type);
            GeometryChildren(owner, node, syntax, *type, depth);
        }
    } else if (symbol.kind == ModuleSymbolKind::Component) {
        const auto target = Ref(symbol);
        node.target = target;
        calls_[owner].insert(target);
        ComponentArguments(owner, node, syntax, target, depth);
    } else if (symbol.kind == ModuleSymbolKind::Geometry) {
        Fail(owner, syntax.name_span,
             "Geometry must be a child of a supported type; commands require Contour");
    } else {
        Fail(owner, syntax.name_span, "Expected native type or component invocation");
    }
    return node;
}

std::size_t TypedModuleBinder::VisitCalls(const DeclarationRef &ref,
                                          std::map<DeclarationRef, unsigned> &marks,
                                          std::map<DeclarationRef, std::size_t> &heights,
                                          std::size_t depth) const
{
    Check(depth);
    if (marks[ref] == 1) {
        Fail(ref, ir_.Declaration(ref)->span, "Component invocation cycle");
    }
    if (marks[ref] == 2) {
        Check(depth + heights.at(ref));
        return heights.at(ref);
    }

    marks[ref] = 1;
    std::size_t height{};
    const auto edges = calls_.find(ref);
    if (edges != calls_.end()) {
        for (const auto &child : edges->second) {
            height = std::max(height, 1 + VisitCalls(child, marks, heights, depth + 1));
        }
    }
    Check(depth + height);
    heights[ref] = height;
    marks[ref] = 2;
    return height;
}

void TypedModuleBinder::CheckCalls() const
{
    std::map<DeclarationRef, unsigned> marks;
    std::map<DeclarationRef, std::size_t> heights;
    for (const auto &[root, edges] : calls_) {
        VisitCalls(root, marks, heights, 0);
    }
}
} // namespace prism::runtime
