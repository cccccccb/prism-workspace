#include "prism/runtime/dsl_module.hpp"
#include <algorithm>
#include <nlohmann/json.hpp>

namespace prism::runtime {
namespace {
using Json = nlohmann::json;

template <typename Tag> Json Key(const SymbolKey<Tag> &key)
{
    return Json{{"module", key.module.value}, {"symbol", key.symbol.value}};
}

template <typename Tag> Json OptionalKey(const std::optional<SymbolKey<Tag>> &key)
{
    return key ? Key(*key) : Json(nullptr);
}

template <typename Tag> Json Keys(std::vector<SymbolKey<Tag>> keys, bool ordered = false)
{
    if (!ordered) {
        std::sort(keys.begin(), keys.end());
    }
    auto result = Json::array();
    for (const auto &key : keys) {
        result.push_back(Key(key));
    }
    return result;
}

template <typename T> std::vector<T> Sorted(std::vector<T> values)
{
    std::sort(values.begin(), values.end());
    return values;
}

struct DefaultValueEncoder {
    Json operator()(double value) const
    {
        return value;
    }

    Json operator()(bool value) const
    {
        return value;
    }

    Json operator()(const std::string &value) const
    {
        return value;
    }

    Json operator()(contracts::Color value) const
    {
        return Json::array({value.r, value.g, value.b, value.a});
    }

    Json operator()(contracts::ResourceId) const
    {
        // Runtime ResourceId is not a persistent descriptor identity.
        throw ModuleError(ModuleErrorCode::InvalidManifest,
                          "Catalog resource defaults require stable resource references (D6)");
    }
};

void to_json(Json &json, const PropertyDescriptor &value)
{
    Json default_value;
    Json modifier_default;
    if (value.default_value) {
        default_value = Json{{"storage", value.default_value->index()},
                             {"value", std::visit(DefaultValueEncoder{}, *value.default_value)}};
    }
    if (value.modifier_default) {
        modifier_default =
            Json{{"storage", value.modifier_default->index()},
                 {"value", std::visit(DefaultValueEncoder{}, *value.modifier_default)}};
    }
    json = Json{{"key", Key(value.key)},
                {"name", value.name},
                {"type", value.type},
                {"affects", value.affects},
                {"stored_type", value.stored_type},
                {"target", value.target ? Json(*value.target) : Json(nullptr)},
                {"min", value.min_value},
                {"max", value.max_value},
                {"zero", value.allow_zero},
                {"transition", Sorted(value.transition_kinds)},
                {"state", Sorted(value.state_kinds)},
                {"strings", Sorted(value.accepted_strings)},
                {"string_limit", value.string_limit},
                {"empty", value.allow_empty},
                {"sources", value.sources},
                {"resource", value.resource ? Json{{"kind", value.resource->kind},
                                                   {"media", Sorted(value.resource->media_types)},
                                                   {"max_bytes", value.resource->max_bytes}}
                                            : Json(nullptr)},
                {"modifier_default", modifier_default},
                {"value_type", OptionalKey(value.value_type)},
                {"default", default_value}};
}

void to_json(Json &json, const TypeDescriptor &value)
{
    auto bounds = Json::array();
    std::map<PropertyKey, const PropertyBounds *> ordered;
    for (const auto &bound : value.bounds) {
        ordered.emplace(bound.property, &bound);
    }
    for (const auto &[key, bound] : ordered) {
        bounds.push_back(
            Json{{"property", Key(key)}, {"min", bound->minimum}, {"max", bound->maximum}});
    }
    json = Json{{"key", Key(value.key)},
                {"name", value.name},
                {"kind", value.kind},
                {"lowering", value.lowering},
                {"content_type", OptionalKey(value.content_type)},
                {"slot_component", OptionalKey(value.slot_component)},
                {"base", OptionalKey(value.base)},
                {"dependencies", Keys(value.dependencies)},
                {"properties", Keys(value.properties)},
                {"positional", Keys(value.positional, true)},
                {"children", value.allows_children},
                {"label", OptionalKey(value.label_type)},
                {"spacing", value.default_spacing},
                {"native_mask", Json(value.allowed_properties.words)},
                {"required", Keys(value.required_properties)},
                {"bounds", bounds}};
}

void to_json(Json &json, const ValueTypeDescriptor &value)
{
    auto members = Json::array();
    // Member indexes are catalog local; digest uses canonical names/values.
    std::map<std::string, const EnumMemberDescriptor *> ordered;
    for (const auto &member : value.members) {
        ordered.emplace(member.name, &member);
    }
    for (const auto &[name, member] : ordered) {
        members.push_back(
            Json{{"name", name},
                 {"storage", member->value.index()},
                 {"value", std::visit(DefaultValueEncoder{}, member->value)},
                 {"semantic_code",
                  member->semantic_code ? Json(*member->semantic_code) : Json(nullptr)}});
    }
    PropertyDescriptor contract;
    static_cast<ValueContract &>(contract) = value.contract;
    Json encoded;
    to_json(encoded, contract);
    json = Json{{"key", Key(value.key)},
                {"name", value.name},
                {"role", value.role},
                {"contract", encoded},
                {"members", members}};
}

void to_json(Json &json, const ExtensionDescriptor &value)
{
    auto fields = Json::array();
    std::map<ExtensionFieldRole, const ExtensionFieldDescriptor *> ordered;
    for (const auto &field : value.fields) {
        ordered.emplace(field.role, &field);
    }
    for (const auto &[role, field] : ordered) {
        PropertyDescriptor contract;
        static_cast<ValueContract &>(contract) = field->contract;
        Json encoded;
        to_json(encoded, contract);
        fields.push_back(Json{{"name", field->name},
                              {"role", role},
                              {"contract", encoded},
                              {"value_type", OptionalKey(field->value_type)},
                              {"required", field->required},
                              {"integer", field->integer}});
    }
    json = Json{{"key", Key(value.key)},
                {"name", value.name},
                {"strategy", value.strategy},
                {"kinds", Sorted(value.kinds)},
                {"fields", fields}};
}

void to_json(Json &json, const GeometryDescriptor &value)
{
    auto fields = Json::array();
    std::map<GeometryFieldRole, const GeometryFieldDescriptor *> ordered;
    for (const auto &field : value.fields) {
        ordered.emplace(field.role, &field);
    }
    for (const auto &[role, field] : ordered) {
        PropertyDescriptor contract;
        static_cast<ValueContract &>(contract) = field->contract;
        Json encoded;
        to_json(encoded, contract);
        fields.push_back(Json{{"name", field->name},
                              {"role", role},
                              {"contract", encoded},
                              {"value_type", OptionalKey(field->value_type)},
                              {"required", field->required}});
    }
    json = Json{{"key", Key(value.key)},      {"name", value.name},
                {"strategy", value.strategy}, {"kinds", Sorted(value.kinds)},
                {"fields", fields},           {"recipes", Keys(value.recipes)}};
}

struct CatalogSnapshot {
    const FrozenCatalog &catalog;
};

void to_json(Json &json, const DomainDescriptor &value)
{
    auto fields = Json::array();
    std::map<DomainFieldRole, const DomainFieldDescriptor *> ordered;
    for (const auto &field : value.fields) {
        ordered.emplace(field.role, &field);
    }
    for (const auto &[role, field] : ordered) {
        PropertyDescriptor contract;
        static_cast<ValueContract &>(contract) = field->contract;
        Json encoded;
        to_json(encoded, contract);
        auto cases = Json::array();
        std::map<unsigned, const DomainFieldCase *> case_order;
        for (const auto &item : field->cases) {
            case_order.emplace(item.selector_code, &item);
        }
        for (const auto &[code, item] : case_order) {
            static_cast<ValueContract &>(contract) = item->contract;
            Json case_contract;
            to_json(case_contract, contract);
            cases.push_back(Json{{"code", code},
                                 {"contract", case_contract},
                                 {"value_type", OptionalKey(item->value_type)}});
        }
        fields.push_back(
            Json{{"name", field->name},
                 {"role", role},
                 {"contract", encoded},
                 {"value_type", OptionalKey(field->value_type)},
                 {"required", field->required},
                 {"list", field->list},
                 {"max_items", field->max_items},
                 {"selector", field->selector ? Json(*field->selector) : Json(nullptr)},
                 {"cases", cases}});
    }
    json = Json{{"key", Key(value.key)},
                {"name", value.name},
                {"strategy", value.strategy},
                {"root", value.root},
                {"fields", fields},
                {"children", Sorted(value.children)},
                {"max_children", value.max_children},
                {"positional", value.positional}};
}

void to_json(Json &json, const CatalogSnapshot &snapshot)
{
    auto modules = Json::array();
    std::map<ModuleId, std::vector<ModuleId>> module_order;
    for (const auto &module : snapshot.catalog.Modules()) {
        module_order.emplace(module.id, Sorted(module.dependencies));
    }
    for (const auto &[id, dependencies] : module_order) {
        std::vector<std::string> names;
        for (const auto &dependency : dependencies) {
            names.push_back(dependency.value);
        }
        modules.push_back(Json{{"id", id.value}, {"dependencies", names}});
    }
    auto primitives = Json::array();
    std::map<Kind, bool> primitive_order;
    for (const auto &primitive : snapshot.catalog.Primitives()) {
        primitive_order.emplace(primitive.kind, primitive.supports_contour);
    }
    for (const auto &[kind, contour] : primitive_order) {
        primitives.push_back(Json{{"kind", kind}, {"contour", contour}});
    }
    auto properties = Json::array();
    std::map<PropertyKey, const PropertyDescriptor *> property_order;
    for (const auto &property : snapshot.catalog.Properties()) {
        property_order.emplace(property.key, &property);
    }
    for (const auto &[key, property] : property_order) {
        Json encoded;
        to_json(encoded, *property);
        properties.push_back(std::move(encoded));
    }
    auto types = Json::array();
    std::map<TypeKey, const TypeDescriptor *> type_order;
    for (const auto &type : snapshot.catalog.Types()) {
        type_order.emplace(type.key, &type);
    }
    for (const auto &[key, type] : type_order) {
        Json encoded;
        to_json(encoded, *type);
        types.push_back(std::move(encoded));
    }
    auto values = Json::array();
    std::map<ValueTypeKey, const ValueTypeDescriptor *> value_order;
    for (const auto &value : snapshot.catalog.ValueTypes()) {
        value_order.emplace(value.key, &value);
    }
    for (const auto &[key, value] : value_order) {
        Json encoded;
        to_json(encoded, *value);
        values.push_back(std::move(encoded));
    }
    auto extensions = Json::array();
    std::map<ExtensionKey, const ExtensionDescriptor *> extension_order;
    for (const auto &extension : snapshot.catalog.Extensions()) {
        extension_order.emplace(extension.key, &extension);
    }
    for (const auto &[key, extension] : extension_order) {
        Json encoded;
        to_json(encoded, *extension);
        extensions.push_back(std::move(encoded));
    }
    auto geometries = Json::array();
    std::map<GeometryKey, const GeometryDescriptor *> geometry_order;
    for (const auto &geometry : snapshot.catalog.Geometries()) {
        geometry_order.emplace(geometry.key, &geometry);
    }
    for (const auto &[key, geometry] : geometry_order) {
        Json encoded;
        to_json(encoded, *geometry);
        geometries.push_back(std::move(encoded));
    }
    auto domains = Json::array();
    std::map<DomainKey, const DomainDescriptor *> domain_order;
    for (const auto &domain : snapshot.catalog.Domains()) {
        domain_order.emplace(domain.key, &domain);
    }
    for (const auto &[key, domain] : domain_order) {
        Json encoded;
        to_json(encoded, *domain);
        domains.push_back(std::move(encoded));
    }
    json = Json{{"domains", domains},       {"geometries", geometries},
                {"extensions", extensions}, {"values", values},
                {"modules", modules},       {"primitives", primitives},
                {"properties", properties}, {"types", types}};
}
} // namespace

class CatalogDigestAccess {
public:
    static ContentDigest Get(const FrozenCatalog &catalog)
    {
        std::call_once(catalog.content_digest_once_, &CatalogDigestAccess::Initialize, &catalog);
        return {catalog.content_digest_};
    }

private:
    static void Initialize(const FrozenCatalog *catalog)
    {
        const auto digest = DigestContent(Json(CatalogSnapshot{*catalog}).dump());
        catalog->content_digest_ = digest.bytes;
    }
};

ContentDigest CatalogContentDigest(const FrozenCatalog &catalog)
{
    return CatalogDigestAccess::Get(catalog);
}
} // namespace prism::runtime
