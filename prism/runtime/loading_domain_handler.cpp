#include "prism/runtime/loading_domain_handler.hpp"
#include "load_plan_p.hpp"
#include <algorithm>
#include <iterator>
#include <limits>
#include <set>
#include <utility>

namespace prism::runtime {
LoadingDomainHandler::LoadingDomainHandler(SourceOrigin origin) : origin_(std::move(origin))
{
}

[[noreturn]] void LoadingDomainHandler::Error(SourceSpan span, std::string message) const
{
    throw DomainBindingError(origin_, span, std::move(message));
}

const BoundDomainField &LoadingDomainHandler::Get(const BoundDomain &node,
                                                  DomainFieldRole role) const
{
    const auto found = node.fields.find(role);
    if (found == node.fields.end()) {
        Error(node.span, "Missing bound Loading field");
    }
    return found->second;
}

const PropertyValue &LoadingDomainHandler::Scalar(const BoundDomain &node,
                                                  DomainFieldRole role) const
{
    const auto &field = Get(node, role);
    const auto *value = std::get_if<PropertyValue>(&field.value);
    if (!value) {
        Error(field.span, "Loading field requires a scalar");
    }
    return *value;
}

std::string LoadingDomainHandler::Text(const BoundDomain &node, DomainFieldRole role) const
{
    const auto *text = std::get_if<std::string>(&Scalar(node, role));
    if (!text) {
        Error(Get(node, role).span, "Loading field requires a string");
    }
    return *text;
}

std::filesystem::path LoadingDomainHandler::Path(const BoundDomain &node,
                                                 DomainFieldRole role) const
{
    const auto &field = Get(node, role);
    try {
        return LoadRelativePath(Text(node, role), {}, static_cast<int>(field.span.begin.line));
    } catch (const LoadFailure &error) {
        Error(field.span, error.Diagnostic().message);
    }
}

LoadBinding LoadingDomainHandler::Binding(const BoundDomain &node) const
{
    LoadBinding binding;
    binding.name = Text(node, DomainFieldRole::Name);
    binding.line = static_cast<int>(node.span.begin.line);
    if (!IsLoadIdentifier(binding.name)) {
        Error(Get(node, DomainFieldRole::Name).span, "Invalid binding name: " + binding.name);
    }
    const auto &type = Get(node, DomainFieldRole::BindingType);
    if (!type.code) {
        Error(type.span, "Binding type requires a registered semantic code");
    }
    ValueContract contract;
    contract.stored_type = static_cast<StoredValueType>(*type.code);
    const LoadBindingType types[] = {LoadBindingType::Number, LoadBindingType::Color,
                                     LoadBindingType::Boolean, LoadBindingType::String};
    const DslValueType values[] = {DslValueType::Number, DslValueType::Color, DslValueType::Boolean,
                                   DslValueType::String};
    if (*type.code >= std::size(types)) {
        Error(type.span, "Unknown Binding type semantic code");
    }
    binding.type = types[*type.code];
    contract.type = values[*type.code];
    contract.min_value = -std::numeric_limits<double>::max();
    contract.max_value = std::numeric_limits<double>::max();
    binding.initial = Scalar(node, DomainFieldRole::Initial);
    if (!ValidPropertyValue(contract, binding.initial)) {
        Error(Get(node, DomainFieldRole::Initial).span, "Binding initial value has wrong type");
    }
    return binding;
}

LoadUnit LoadingDomainHandler::Component(const BoundDomain &node) const
{
    LoadUnit unit;
    unit.id = Text(node, DomainFieldRole::Id);
    unit.line = static_cast<int>(node.span.begin.line);
    if (!IsLoadIdentifier(unit.id)) {
        Error(Get(node, DomainFieldRole::Id).span, "Invalid component ID: " + unit.id);
    }
    unit.source_path = Path(node, DomainFieldRole::Source);
    const auto &phase = Get(node, DomainFieldRole::Phase);
    if (!phase.code || *phase.code > static_cast<unsigned>(LoadPhase::Deferred)) {
        Error(phase.span, "Unknown Loading phase semantic code");
    }
    unit.phase = static_cast<LoadPhase>(*phase.code);
    const auto after = node.fields.find(DomainFieldRole::After);
    if (after == node.fields.end()) {
        return unit;
    }
    const auto *list = std::get_if<std::vector<PropertyValue>>(&after->second.value);
    if (!list || list->size() > kMaxLoadComponents) {
        Error(after->second.span, "After requires a bounded dependency list");
    }
    std::set<std::string> seen;
    for (const auto &value : *list) {
        const auto *id = std::get_if<std::string>(&value);
        if (!id || !IsLoadIdentifier(*id) || *id == unit.id || !seen.insert(*id).second) {
            Error(after->second.span, "Invalid, duplicate or self dependency");
        }
        unit.after.push_back(*id);
    }
    return unit;
}

void LoadingDomainHandler::Visit(const LoadDefinition &plan, const LoadUnit &unit,
                                 std::map<std::string, unsigned> &marks,
                                 const std::map<std::string, SourceSpan> &spans) const
{
    auto &mark = marks[unit.id];
    if (mark == 2) {
        return;
    }
    if (mark == 1) {
        Error(spans.at(unit.id), "Component dependency cycle: " + unit.id);
    }
    mark = 1;
    for (const auto &id : unit.after) {
        const auto dependency = std::find_if(plan.components.begin(), plan.components.end(),
                                             [&id](const auto &item) { return item.id == id; });
        if (dependency == plan.components.end()) {
            Error(spans.at(unit.id), "Unknown component dependency: " + id);
        }
        if (unit.phase == LoadPhase::Critical && dependency->phase == LoadPhase::Deferred) {
            Error(spans.at(unit.id), "Critical component cannot depend on deferred component");
        }
        Visit(plan, *dependency, marks, spans);
    }
    mark = 2;
}

void LoadingDomainHandler::Graph(const LoadDefinition &plan,
                                 const std::map<std::string, SourceSpan> &spans) const
{
    std::map<std::string, unsigned> marks;
    for (const auto &unit : plan.components) {
        Visit(plan, unit, marks, spans);
    }
}

LoadDefinition LoadingDomainHandler::Lower(const BoundDomain &root) const
{
    if (root.strategy != DomainStrategy::LoadInterface) {
        Error(root.span, "Loading root requires the Interface strategy");
    }
    LoadDefinition plan;
    plan.layout_path = Path(root, DomainFieldRole::Layout);
    std::set<std::string> bindings;
    std::map<std::string, SourceSpan> units;
    for (const auto &child : root.children) {
        if (!child.children.empty()) {
            Error(child.span, "Loading child declaration must be a leaf");
        }
        switch (child.strategy) {
        case DomainStrategy::LoadBinding: {
            auto binding = Binding(child);
            if (!bindings.insert(binding.name).second) {
                Error(child.span, "Duplicate binding declaration: " + binding.name);
            }
            plan.bindings.push_back(std::move(binding));
            break;
        }
        case DomainStrategy::LoadComponent: {
            auto unit = Component(child);
            if (!units.emplace(unit.id, child.span).second) {
                Error(child.span, "Duplicate component ID: " + unit.id);
            }
            if (plan.components.size() == kMaxLoadComponents) {
                Error(child.span, "Component count exceeds limit of 128");
            }
            plan.components.push_back(std::move(unit));
            break;
        }
        default:
            Error(child.span, "Unsupported Loading child strategy");
        }
    }
    if (plan.components.empty()) {
        Error(root.span, "Interface requires at least one component");
    }
    Graph(plan, units);
    return plan;
}
} // namespace prism::runtime
