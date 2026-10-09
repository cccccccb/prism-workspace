#include "dsl_component_expansion_p.hpp"
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace prism::runtime {
TypedModuleLease ExpandedComponent::Module() const
{
    return module_;
}

DeclarationRef ExpandedComponent::Entry() const
{
    return entry_;
}

const ExpandedNode &ExpandedComponent::Root() const
{
    return root_;
}

std::span<const ComponentInstance> ExpandedComponent::Instances() const
{
    return instances_;
}

std::size_t ExpandedComponent::NodeCount() const
{
    return node_count_;
}

ComponentExpander::ComponentExpander(TypedModuleLease module, DeclarationRef entry,
                                     std::stop_token stop, ComponentExpansionLimits limits)
    : stop_(stop), limits_(limits)
{
    if (!module || !limits.nodes || limits.nodes > 8192 || !limits.instances ||
        limits.instances > 8192 || !limits.steps || limits.steps > 65536 || !limits.expressions ||
        limits.expressions > 65536 || !limits.depth || limits.depth > 64 || !limits.literal_bytes ||
        limits.literal_bytes > 8 * 1024 * 1024 || !limits.output_bytes ||
        limits.output_bytes > 8 * 1024 * 1024) {
        throw std::invalid_argument("Invalid component expansion context/limits");
    }

    result_.module_ = std::move(module);
    result_.entry_ = std::move(entry);
}

const TypedDeclaration &ComponentExpander::Declaration(const DeclarationRef &ref) const
{
    const auto *declaration = result_.module_->Declaration(ref);
    if (!declaration) {
        throw std::invalid_argument("Declaration is outside the expansion module");
    }
    return *declaration;
}

void ComponentExpander::Fail(const Environment &frame, SourceSpan span, std::string message,
                             ModuleErrorCode code) const
{
    SourceOrigin origin;
    for (const auto &source : result_.module_->Sources()) {
        if (source.id == (span.source.value ? span.source : frame.declaration.source)) {
            origin = {source.id, source.source->uri};
            break;
        }
    }
    message += " [instances:";
    auto current = std::optional<ComponentInstanceId>{frame.instance};
    while (current) {
        const auto &instance = result_.instances_.at(current->value - 1);
        message +=
            " " + Declaration(instance.declaration).name + "#" + std::to_string(instance.id.value);
        current = instance.parent;
    }
    message += "]";
    throw ModuleError(code, std::move(message), std::move(origin), span);
}

void ComponentExpander::Check(const Environment &frame, SourceSpan span, std::size_t depth) const
{
    CheckSourceCancellation(stop_);
    if (depth > limits_.depth) {
        Fail(frame, span, "Component expansion depth exceeded", ModuleErrorCode::Budget);
    }
}

void ComponentExpander::CountText(const Environment &frame, SourceSpan span, std::string_view text)
{
    if (text.size() > limits_.literal_bytes - literal_bytes_) {
        Fail(frame, span, "Expanded literal byte budget exceeded", ModuleErrorCode::Budget);
    }
    literal_bytes_ += text.size();
    CountBytes(frame, span, text.size());
}

void ComponentExpander::CountBytes(const Environment &frame, SourceSpan span, std::size_t bytes)
{
    if (bytes > limits_.output_bytes - output_bytes_) {
        Fail(frame, span, "Expanded output byte budget exceeded", ModuleErrorCode::Budget);
    }
    output_bytes_ += bytes;
}

ComponentInstanceId ComponentExpander::Instance(ComponentInstanceRole role, DeclarationRef ref,
                                                SourceSpan span,
                                                std::optional<ComponentInstanceId> parent,
                                                std::vector<std::size_t> path)
{
    CheckSourceCancellation(stop_);
    if (result_.instances_.size() >= limits_.instances) {
        const Environment frame{ref, parent.value_or(ComponentInstanceId{1}), {}, {}};
        Fail(frame, span, "Component instance budget exceeded", ModuleErrorCode::Budget);
    }
    const ComponentInstanceId id{result_.instances_.size() + 1};
    result_.instances_.push_back({id, parent, role, std::move(ref), span, std::move(path), {}});
    const Environment frame{result_.instances_.back().declaration, id, {}, {}};
    CountBytes(frame, span,
               sizeof(ComponentInstance) +
                   result_.instances_.back().node_path.size() * sizeof(std::size_t));
    CountText(frame, span, result_.instances_.back().declaration.module.value);
    return id;
}

ComponentExpander::Frame ComponentExpander::Invoke(const TypedNode &node, const DeclarationRef &ref,
                                                   const Frame &caller,
                                                   const std::vector<std::size_t> &path)
{
    const auto &declaration = Declaration(ref);
    if (declaration.kind != ModuleSymbolKind::Component || !declaration.root) {
        Fail(*caller, node.span, "Expected a visual component declaration");
    }
    if (std::find(caller->calls.begin(), caller->calls.end(), ref) != caller->calls.end()) {
        Fail(*caller, node.span, "Component expansion cycle");
    }

    Environment frame{
        ref,
        Instance(ComponentInstanceRole::Component, ref, node.span, caller->instance, path),
        {},
        caller->calls};
    frame.calls.push_back(ref);
    std::vector<Value> arguments;
    for (const auto &argument : node.arguments) {
        auto value = Evaluate(argument.expression, caller);
        ValidateParameter(value, declaration.parameters.at(argument.parameter.index), caller);
        if (const auto *scalar = std::get_if<Scalar>(&value)) {
            CountBytes(frame, scalar->span, sizeof(ExpandedArgument));
            if (const auto *literal = std::get_if<PropertyValue>(&scalar->value)) {
                if (const auto *text = std::get_if<std::string>(literal)) {
                    CountText(frame, scalar->span, *text);
                }
            } else if (const auto *theme = std::get_if<BoundThemeValue>(&scalar->value)) {
                CountText(frame, scalar->span, theme->name);
            }
            CountText(frame, scalar->span, ref.module.value);
            if (const auto *model = std::get_if<ModelSlotRef>(&scalar->value)) {
                CountText(frame, scalar->span, model->owner.module.value);
            }
            result_.instances_.at(frame.instance.value - 1)
                .arguments.push_back({argument.parameter, scalar->value, scalar->span});
        }
        arguments.push_back(std::move(value));
    }
    frame.arguments = std::make_shared<const std::vector<Value>>(std::move(arguments));
    return std::make_shared<const Environment>(std::move(frame));
}

ExpandedComponentLease ComponentExpander::Build()
{
    CheckSourceCancellation(stop_);
    const auto &entry = Declaration(result_.entry_);
    if (entry.kind != ModuleSymbolKind::Document || !entry.root) {
        throw std::invalid_argument("Expansion entry requires a visual document");
    }

    Environment frame{entry.identity,
                      Instance(ComponentInstanceRole::Document, entry.identity, entry.span, {}, {}),
                      {},
                      {}};
    const auto root_frame = std::make_shared<const Environment>(std::move(frame));
    std::vector<ExpandedNode> roots;
    Emit(*entry.root, root_frame, roots, {}, true, false, false, 0);
    if (roots.size() != 1) {
        Fail(*root_frame, entry.root->span, "Expanded document requires exactly one native root");
    }
    result_.root_ = std::move(roots.front());
    CheckSourceCancellation(stop_);

    return std::make_shared<const ExpandedComponent>(std::move(result_));
}

ExpandedComponentLease ExpandComponent(TypedModuleLease module, const DeclarationRef &entry,
                                       std::stop_token stop, ComponentExpansionLimits limits)
{
    return ComponentExpander(std::move(module), entry, stop, limits).Build();
}
} // namespace prism::runtime
