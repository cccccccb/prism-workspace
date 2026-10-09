#pragma once
#include "prism/runtime/dsl_component_expansion.hpp"

namespace prism::runtime {
class ComponentExpander {
public:
    ComponentExpander(TypedModuleLease, DeclarationRef, std::stop_token, ComponentExpansionLimits);
    ExpandedComponentLease Build();

private:
    struct Environment;

    struct Scalar {
        std::optional<ValueTypeKey> type;
        ExpandedValue value;
        SourceSpan span;
    };

    struct Content {
        TypedNodeListLease list;
        std::shared_ptr<const Environment> environment;
    };

    using Value = std::variant<Scalar, Content>;

    struct Environment {
        DeclarationRef declaration;
        ComponentInstanceId instance;
        std::shared_ptr<const std::vector<Value>> arguments;
        std::vector<DeclarationRef> calls;
    };

    using Frame = std::shared_ptr<const Environment>;

    ExpandedComponent result_;
    std::stop_token stop_;
    ComponentExpansionLimits limits_;
    std::size_t steps_{};
    std::size_t expressions_{};
    std::size_t literal_bytes_{};
    std::size_t output_bytes_{};
    std::size_t effects_{};

    [[noreturn]] void Fail(const Environment &, SourceSpan, std::string,
                           ModuleErrorCode = ModuleErrorCode::InvalidSemantic) const;
    void Check(const Environment &, SourceSpan, std::size_t depth) const;
    void CountText(const Environment &, SourceSpan, std::string_view);
    void CountBytes(const Environment &, SourceSpan, std::size_t);
    const TypedDeclaration &Declaration(const DeclarationRef &) const;
    Value Evaluate(const TypedExpression &, const Frame &);
    void ValidateParameter(const Value &, const TypedParameter &, const Frame &);
    Scalar ScalarValue(const TypedExpression &, const Frame &);
    ExpandedProperty Property(const TypedProperty &, const Frame &, bool state);
    ComponentInstanceId Instance(ComponentInstanceRole, DeclarationRef, SourceSpan,
                                 std::optional<ComponentInstanceId>, std::vector<std::size_t>);
    Frame Invoke(const TypedNode &, const DeclarationRef &, const Frame &,
                 const std::vector<std::size_t> &);
    void Emit(const TypedNode &, const Frame &, std::vector<ExpandedNode> &,
              const std::vector<std::size_t> &, bool root, bool visual, bool target,
              std::size_t depth);
    ExpandedNode Native(const TypedNode &, const TypeDescriptor &, const Frame &,
                        const std::vector<std::size_t> &, bool root, bool visual, bool target,
                        std::size_t depth);
    void Extensions(ExpandedNode &, const TypedNode &, const Frame &, bool visual, bool target);
    void Presentation(const ExpandedNode &, const Frame &, bool visual);
};
} // namespace prism::runtime
