#include "dsl_typed_module_p.hpp"
#include <utility>

namespace prism::runtime {
TypedExpression TypedModuleBinder::NodeList(const DeclarationRef &owner,
                                            const SyntaxValue::List &values,
                                            const ExpectedValue &expected, SourceSpan span,
                                            std::size_t depth)
{
    TypedNodeList list{owner, {}};
    for (const auto &value : values) {
        Check(depth);
        CountExpression();
        const auto *call = std::get_if<SyntaxValue::Call>(&value.data);
        if (!call || !*call) {
            Fail(owner, value.span, "Nodes list requires node/component calls");
        }

        SyntaxNode node;
        node.name = (*call)->name;
        node.arguments = (*call)->arguments;
        node.span = (*call)->span;
        node.name_span = (*call)->name_span;
        node.line = static_cast<int>(node.span.begin.line);
        list.nodes.push_back(Node(owner, node, depth + 1));
    }
    return {expected.type, std::make_shared<const TypedNodeList>(std::move(list)), span};
}

void TypedModuleBinder::BindContent(const DeclarationRef &owner, TypedNode &node,
                                    const SyntaxNode &syntax, const TypeDescriptor &type,
                                    std::size_t depth)
{
    if (syntax.arguments.size() != 1 || !syntax.arguments.front().name.empty() ||
        syntax.has_child_block || !syntax.children.empty() || !syntax.modifiers.empty()) {
        Fail(owner, syntax.span, "Content projection requires one positional Nodes value");
    }

    const auto &argument = syntax.arguments.front();
    node.content = Expression(owner, argument.value, Type(*type.content_type), false, depth + 1);
}
} // namespace prism::runtime
