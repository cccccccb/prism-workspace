#include "dsl_native_properties_p.hpp"
#include "prism/runtime/dsl_catalog.hpp"
#include "prism/runtime/dsl_schema.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <utility>

namespace prism::runtime {
namespace {
[[noreturn]] void Fail(CatalogErrorCode code, const std::string &message)
{
    throw CatalogError(code, message);
}

bool Identifier(std::string_view name, bool qualified = false)
{
    bool first = true;
    for (const char c : name) {
        if (qualified && c == '.' && !first) {
            first = true;
            continue;
        }
        const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
        if (!letter && (first || c < '0' || c > '9')) {
            return false;
        }
        first = false;
    }
    return !first;
}

template <typename Key> void ValidateKey(const Key &key, std::string_view name)
{
    if (!key.symbol.value || !Identifier(key.module.value, true) || !Identifier(name)) {
        Fail(CatalogErrorCode::InvalidDescriptor,
             "Invalid symbol: " + key.module.value + "." + std::string(name));
    }
}

std::vector<std::size_t> ValidateGraph(const std::vector<std::vector<std::size_t>> &edges,
                                       std::string_view label)
{
    std::vector<std::size_t> order;
    std::vector<unsigned> marks(edges.size());
    std::vector<std::pair<std::size_t, std::size_t>> stack;
    for (std::size_t root = 0; root < edges.size(); ++root) {
        if (marks[root]) {
            continue;
        }
        marks[root] = 1;
        stack.emplace_back(root, 0);
        while (!stack.empty()) {
            auto &[node, next] = stack.back();
            if (next == edges[node].size()) {
                marks[node] = 2;
                order.push_back(node);
                stack.pop_back();
                continue;
            }
            const auto child = edges[node][next++];
            if (marks[child] == 1) {
                Fail(CatalogErrorCode::Cycle,
                     std::string(label) + " cycle at index " + std::to_string(child));
            }
            if (!marks[child]) {
                marks[child] = 1;
                stack.emplace_back(child, 0);
            }
        }
    }
    return order;
}

class ModuleValidator {
public:
    explicit ModuleValidator(const std::vector<ModuleDescriptor> &modules) : modules_(modules)
    {
        for (std::size_t i = 0; i < modules.size(); ++i) {
            if (!Identifier(modules[i].id.value, true)) {
                Fail(CatalogErrorCode::InvalidDescriptor, "Invalid module id");
            }
            if (!indices_.emplace(modules[i].id, i).second) {
                Fail(CatalogErrorCode::Duplicate, "Duplicate module: " + modules[i].id.value);
            }
        }

        std::vector<std::vector<std::size_t>> edges(modules.size());
        for (std::size_t i = 0; i < modules.size(); ++i) {
            std::set<ModuleId> seen;
            for (const auto &dependency : modules[i].dependencies) {
                if (!seen.insert(dependency).second) {
                    Fail(CatalogErrorCode::Duplicate, "Duplicate module dependency");
                }
                edges[i].push_back(Index(dependency));
            }
        }
        ValidateGraph(edges, "Module dependency");
    }

    void Reference(const ModuleId &owner, const ModuleId &target) const
    {
        const auto &module = modules_[Index(owner)];
        Index(target);
        if (owner != target && std::find(module.dependencies.begin(), module.dependencies.end(),
                                         target) == module.dependencies.end()) {
            Fail(CatalogErrorCode::MissingReference,
                 owner.value + " must declare dependency " + target.value);
        }
    }

private:
    std::size_t Index(const ModuleId &id) const
    {
        const auto found = indices_.find(id);
        if (found == indices_.end()) {
            Fail(CatalogErrorCode::MissingReference, "Missing module: " + id.value);
        }
        return found->second;
    }

    const std::vector<ModuleDescriptor> &modules_;
    std::map<ModuleId, std::size_t> indices_;
};

void ValidateKinds(const std::vector<Kind> &kinds, const std::set<Kind> &primitives)
{
    std::set<Kind> seen;
    for (const auto kind : kinds) {
        if (!primitives.contains(kind)) {
            Fail(CatalogErrorCode::MissingReference, "Missing animation primitive");
        }
        if (!seen.insert(kind).second) {
            Fail(CatalogErrorCode::Duplicate, "Duplicate animation primitive");
        }
    }
}

bool NativeCapabilities(const PropertyDescriptor &property, const PropertyDescriptor &native)
{
    if (native.stored_type != property.stored_type || native.type != property.type ||
        (property.sources & ~native.sources) ||
        (static_cast<unsigned>(property.affects) & static_cast<unsigned>(native.affects)) !=
            static_cast<unsigned>(native.affects)) {
        return false;
    }
    for (const auto kind : property.transition_kinds) {
        if (std::find(native.transition_kinds.begin(), native.transition_kinds.end(), kind) ==
            native.transition_kinds.end()) {
            return false;
        }
    }
    for (const auto kind : property.state_kinds) {
        if (std::find(native.state_kinds.begin(), native.state_kinds.end(), kind) ==
            native.state_kinds.end()) {
            return false;
        }
    }
    return true;
}

void ValidateProperty(const PropertyDescriptor &property, const std::set<Kind> &primitives)
{
    ValidateKey(property.key, property.name);
    const std::set<std::string> values(property.accepted_strings.begin(),
                                       property.accepted_strings.end());
    if (values.size() != property.accepted_strings.size()) {
        Fail(CatalogErrorCode::Duplicate, "Duplicate enum value on " + property.name);
    }
    const auto *native = property.target ? NativePropertyDescriptor(*property.target) : nullptr;
    if (property.target && (!native || !NativeCapabilities(property, *native))) {
        Fail(CatalogErrorCode::InvalidDescriptor,
             "Property contract exceeds native slot capabilities: " + property.name);
    }
    if (!ValidValueContract(property) || (static_cast<unsigned>(property.affects) & ~7U) ||
        (property.target && static_cast<std::size_t>(*property.target) >= prism::ui::kPropCount)) {
        Fail(CatalogErrorCode::InvalidDescriptor, "Invalid property: " + property.name);
    }
    const bool text_transition_only =
        property.target == DslProperty::Text && property.state_kinds.empty() &&
        property.transition_kinds.size() == 1U && property.transition_kinds.front() == Kind::Text;
    if (!text_transition_only && property.stored_type != StoredValueType::Number &&
        property.stored_type != StoredValueType::Color &&
        (!property.transition_kinds.empty() || !property.state_kinds.empty())) {
        Fail(CatalogErrorCode::InvalidDescriptor, "Non-interpolatable property: " + property.name);
    }
    ValidateKinds(property.transition_kinds, primitives);
    ValidateKinds(property.state_kinds, primitives);

    if (property.modifier_default && (!(property.sources & SourceBit(ValueSource::Literal)) ||
                                      !ValidPropertyValue(property, *property.modifier_default))) {
        Fail(CatalogErrorCode::InvalidDescriptor, "Invalid modifier default on " + property.name);
    }
}

template <typename Map, typename Id> void IndexName(Map &unique, const std::string &name, Id id)
{
    auto [found, inserted] = unique.emplace(name, id);
    if (!inserted) {
        found->second = {};
    }
}

void ResolveConstraints(TypeDescriptor &type, const FrozenCatalog &catalog)
{
    std::set<PropertyKey> required;
    for (const auto &key : type.required_properties) {
        if (!catalog.Allows(catalog.Identity(type.key), catalog.Identity(key))) {
            Fail(CatalogErrorCode::MissingReference, "Required property not allowed: " + type.name);
        }
        if (!required.insert(key).second) {
            Fail(CatalogErrorCode::Duplicate, "Duplicate required property: " + type.name);
        }
    }
    std::set<PropertyKey> bounds;
    for (const auto &bound : type.bounds) {
        const auto *property = catalog.FindProperty(bound.property);
        if (!property ||
            !catalog.Allows(catalog.Identity(type.key), catalog.Identity(bound.property))) {
            Fail(CatalogErrorCode::MissingReference, "Bound property not allowed: " + type.name);
        }
        if (!bounds.insert(bound.property).second) {
            Fail(CatalogErrorCode::Duplicate, "Duplicate property bounds: " + type.name);
        }
        if (property->stored_type != StoredValueType::Number || !std::isfinite(bound.minimum) ||
            !std::isfinite(bound.maximum) || bound.minimum > bound.maximum ||
            bound.minimum < property->min_value || bound.maximum > property->max_value) {
            Fail(CatalogErrorCode::InvalidDescriptor, "Invalid property bounds: " + type.name);
        }
        if (property->default_value) {
            const double number = std::get<double>(*property->default_value);
            if (number < bound.minimum || number > bound.maximum) {
                Fail(CatalogErrorCode::InvalidDescriptor,
                     "Default outside property bounds: " + type.name);
            }
        }
        if (property->target == DslProperty::Spacing && type.default_spacing > 0 &&
            (type.default_spacing < bound.minimum || type.default_spacing > bound.maximum)) {
            Fail(CatalogErrorCode::InvalidDescriptor,
                 "Spacing outside property bounds: " + type.name);
        }
    }
}

void InheritConstraints(TypeDescriptor &type, const TypeDescriptor &base)
{
    for (const auto &key : base.required_properties) {
        if (std::find(type.required_properties.begin(), type.required_properties.end(), key) ==
            type.required_properties.end()) {
            type.required_properties.push_back(key);
        }
    }
    for (const auto &bound : base.bounds) {
        auto found = std::find_if(
            type.bounds.begin(), type.bounds.end(),
            [&bound](const PropertyBounds &item) { return item.property == bound.property; });
        if (found == type.bounds.end()) {
            type.bounds.push_back(bound);
        } else if (found->minimum < bound.minimum || found->maximum > bound.maximum) {
            Fail(CatalogErrorCode::InvalidDescriptor,
                 "Inherited bounds cannot be widened: " + type.name);
        }
    }
}

void ResolveType(std::size_t index, std::vector<TypeDescriptor> &types,
                 const FrozenCatalog &catalog)
{
    auto &type = types[index];
    if (type.base) {
        const auto base_id = catalog.Identity(*type.base);
        const auto &base = types[base_id.value - 1];
        if (base.kind != type.kind || base.lowering != TypeLowering::Native ||
            type.lowering != TypeLowering::Native) {
            Fail(CatalogErrorCode::InvalidDescriptor, "Base primitive differs: " + type.name);
        }
        type.properties.insert(type.properties.end(), base.properties.begin(),
                               base.properties.end());
        InheritConstraints(type, base);
    }

    std::set<PropertyKey> keys;
    std::set<std::string> names;
    for (const auto &key : type.properties) {
        const auto *property = catalog.FindProperty(key);
        if (!keys.insert(key).second || !names.insert(property->name).second) {
            Fail(CatalogErrorCode::Duplicate, "Duplicate property on " + type.name);
        }
        if (property->target) {
            type.allowed_properties |= PropertyBit(*property->target);
        }
    }
    std::set<PropertyKey> positional;
    for (const auto &key : type.positional) {
        if (!keys.contains(key)) {
            Fail(CatalogErrorCode::MissingReference,
                 "Positional property not allowed: " + type.name);
        }
        if (!positional.insert(key).second) {
            Fail(CatalogErrorCode::Duplicate, "Duplicate positional property: " + type.name);
        }
    }
    if (type.default_spacing > 0 &&
        !(type.allowed_properties & PropertyBit(DslProperty::Spacing))) {
        Fail(CatalogErrorCode::InvalidDescriptor, "Spacing default not supported: " + type.name);
    }
    ResolveConstraints(type, catalog);
    const auto *label = type.label_type ? catalog.FindType(*type.label_type) : nullptr;
    if (type.label_type &&
        (type.kind != Kind::Card || !(type.allowed_properties & PropertyBit(DslProperty::Text)) ||
         !label || label->kind != Kind::Text ||
         !(label->allowed_properties & PropertyBit(DslProperty::Text)))) {
        Fail(CatalogErrorCode::InvalidDescriptor, "Invalid label lowering: " + type.name);
    }
}
} // namespace

void CatalogBuilder::AddModule(ModuleDescriptor module)
{
    modules_.push_back(std::move(module));
}

void CatalogBuilder::AddPrimitive(PrimitiveDescriptor primitive)
{
    primitives_.push_back(primitive);
}

void CatalogBuilder::AddProperty(PropertyDescriptor property)
{
    properties_.push_back(std::move(property));
}

void CatalogBuilder::AddType(TypeDescriptor type)
{
    types_.push_back(std::move(type));
}

CatalogLease CatalogBuilder::Freeze() const
{
    if (modules_.size() > 256 || properties_.size() > 16384 || types_.size() > 4096) {
        Fail(CatalogErrorCode::InvalidDescriptor, "Catalog budget exceeded");
    }
    const ModuleValidator modules(modules_);
    auto catalog = std::shared_ptr<FrozenCatalog>(new FrozenCatalog);
    catalog->modules_ = modules_;
    catalog->primitives_ = primitives_;
    catalog->properties_ = properties_;
    catalog->types_ = types_;

    FreezeValueTypes(*catalog);

    std::set<Kind> primitives;
    for (const auto &primitive : primitives_) {
        if (!prism::ui::IsScenePrimitive(primitive.kind)) {
            Fail(CatalogErrorCode::InvalidDescriptor, "Invalid primitive kind");
        }
        if (!primitives.insert(primitive.kind).second) {
            Fail(CatalogErrorCode::Duplicate, "Duplicate primitive");
        }
    }
    for (std::size_t i = 0; i < properties_.size(); ++i) {
        const auto &property = properties_[i];
        ValidateProperty(property, primitives);
        if (property.value_type) {
            const auto *value = catalog->FindValueType(*property.value_type);
            if (!value || value->role != ValueTypeRole::Scalar ||
                value->contract.stored_type != property.stored_type) {
                Fail(CatalogErrorCode::MissingReference,
                     "Invalid property value type: " + property.name);
            }
            modules.Reference(property.key.module, property.value_type->module);
        }
        modules.Reference(property.key.module, property.key.module);
        const PropertyId id{static_cast<std::uint32_t>(i + 1)};
        if (!catalog->property_ids_.emplace(property.key, id).second ||
            !catalog->property_names_
                 .emplace(std::make_pair(property.key.module, property.name), id)
                 .second ||
            (property.target &&
             !catalog->native_properties_.emplace(*property.target, id).second)) {
            Fail(CatalogErrorCode::Duplicate, "Duplicate property: " + property.name);
        }
        IndexName(catalog->unique_properties_, property.name, id);
    }
    for (std::size_t i = 0; i < types_.size(); ++i) {
        const auto &type = types_[i];
        ValidateKey(type.key, type.name);
        modules.Reference(type.key.module, type.key.module);
        if (type.lowering == TypeLowering::Content) {
            const auto *content =
                type.content_type ? catalog->FindValueType(*type.content_type) : nullptr;
            if (!content || content->role != ValueTypeRole::Nodes || type.base ||
                !type.dependencies.empty() || !type.properties.empty() ||
                !type.positional.empty() || type.allows_children || type.label_type ||
                type.default_spacing || !type.required_properties.empty() || !type.bounds.empty() ||
                type.kind != Kind::Card) {
                Fail(CatalogErrorCode::InvalidDescriptor,
                     "Invalid content projection: " + type.name);
            }
            modules.Reference(type.key.module, type.content_type->module);
        } else if ((type.lowering != TypeLowering::Native && type.lowering != TypeLowering::Slot) ||
                   type.content_type) {
            Fail(CatalogErrorCode::InvalidDescriptor, "Invalid type lowering: " + type.name);
        }
        if (type.lowering == TypeLowering::Slot) {
            const auto *property =
                type.slot_component ? catalog->FindProperty(*type.slot_component) : nullptr;
            if (!property || property->target || property->stored_type != StoredValueType::String ||
                property->sources != SourceBit(ValueSource::Literal) || property->allow_empty ||
                property->string_limit > 128 || property->default_value || type.base ||
                type.label_type || type.kind != Kind::Card || !type.allows_children ||
                std::find(type.properties.begin(), type.properties.end(), *type.slot_component) ==
                    type.properties.end() ||
                std::find(type.required_properties.begin(), type.required_properties.end(),
                          *type.slot_component) == type.required_properties.end()) {
                Fail(CatalogErrorCode::InvalidDescriptor, "Invalid Slot lowering: " + type.name);
            }
        } else if (type.slot_component) {
            Fail(CatalogErrorCode::InvalidDescriptor, "Mount identity requires Slot lowering");
        }
        if (!primitives.contains(type.kind) || !std::isfinite(type.default_spacing) ||
            type.default_spacing < 0 || type.default_spacing > 16384 || type.allowed_properties ||
            type.properties.size() > 16384 || type.bounds.size() > 16384 ||
            type.required_properties.size() > 16384) {
            Fail(CatalogErrorCode::InvalidDescriptor, "Invalid type: " + type.name);
        }
        const TypeId id{static_cast<std::uint32_t>(i + 1)};
        if (!catalog->type_ids_.emplace(type.key, id).second ||
            !catalog->type_names_.emplace(std::make_pair(type.key.module, type.name), id).second) {
            Fail(CatalogErrorCode::Duplicate, "Duplicate type: " + type.name);
        }
        IndexName(catalog->unique_types_, type.name, id);
    }

    std::vector<std::vector<std::size_t>> edges(types_.size());
    for (std::size_t i = 0; i < types_.size(); ++i) {
        const auto &type = types_[i];
        auto dependencies = type.dependencies;
        if (type.base) {
            dependencies.push_back(*type.base);
        }
        if (type.label_type) {
            dependencies.push_back(*type.label_type);
        }
        for (const auto &key : dependencies) {
            const auto id = catalog->Identity(key);
            if (!id) {
                Fail(CatalogErrorCode::MissingReference, "Missing type referenced by " + type.name);
            }
            modules.Reference(type.key.module, key.module);
            edges[i].push_back(id.value - 1);
        }
        for (const auto &key : type.properties) {
            if (!catalog->FindProperty(key)) {
                Fail(CatalogErrorCode::MissingReference, "Missing property on " + type.name);
            }
            modules.Reference(type.key.module, key.module);
        }
    }
    const auto order = ValidateGraph(edges, "Type declaration/inheritance");
    for (const auto index : order) {
        ResolveType(index, catalog->types_, *catalog);
    }
    FreezeExtensions(*catalog);
    FreezeGeometries(*catalog);
    FreezeDomains(*catalog);
    return catalog;
}

} // namespace prism::runtime
