#include "dsl_native_geometry_p.hpp"
#include "prism/runtime/dsl_catalog.hpp"
#include <algorithm>
#include <map>
#include <set>
#include <utility>

namespace prism::runtime {
namespace {
[[noreturn]] void Fail(std::string message,
                       CatalogErrorCode code = CatalogErrorCode::InvalidDescriptor)
{
    throw CatalogError(code, std::move(message));
}

bool Identifier(std::string_view text)
{
    if (text.empty() || text.size() > 128) {
        return false;
    }
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (!(c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (i && c >= '0' && c <= '9'))) {
            return false;
        }
    }
    return true;
}

void Dependency(const FrozenCatalog &catalog, const ModuleId &owner, const ModuleId &target)
{
    const auto modules = catalog.Modules();
    const auto module = std::find_if(modules.begin(), modules.end(),
                                     [&owner](const auto &item) { return item.id == owner; });
    if (module == modules.end() ||
        (owner != target && std::find(module->dependencies.begin(), module->dependencies.end(),
                                      target) == module->dependencies.end())) {
        Fail("Missing geometry module dependency", CatalogErrorCode::MissingReference);
    }
}

void ValidateField(const GeometryFieldDescriptor &field, const GeometryFieldDescriptor &native,
                   const FrozenCatalog &catalog)
{
    const auto &a = field.contract;
    const auto &b = native.contract;
    if (!Identifier(field.name) || !ValidValueContract(a) || a.type != b.type ||
        a.stored_type != b.stored_type || a.min_value < b.min_value || a.max_value > b.max_value ||
        (a.allow_zero && !b.allow_zero) || (a.sources & ~b.sources) ||
        a.string_limit > b.string_limit || (a.allow_empty && !b.allow_empty) ||
        field.required != native.required || (b.default_value && !a.default_value) ||
        (field.role == GeometryFieldRole::Recipe && (a.default_value || field.value_type))) {
        Fail("Geometry field exceeds native contract: " + field.name);
    }
    if (!field.value_type) {
        if (native.value_type) {
            Fail("Geometry enum requires a registered value type");
        }
        return;
    }
    const auto *type = catalog.FindValueType(*field.value_type);
    if (!type || type->role != ValueTypeRole::Scalar ||
        type->contract.stored_type != a.stored_type || (a.sources & ~type->contract.sources)) {
        Fail("Missing geometry value type", CatalogErrorCode::MissingReference);
    }
    if (a.stored_type == StoredValueType::Number &&
        (!type->members.empty() || std::max(a.min_value, type->contract.min_value) >
                                       std::min(a.max_value, type->contract.max_value))) {
        Fail("Geometry numeric type requires a nonempty scalar interval");
    }
    if (a.default_value && !ValidPropertyValue(type->contract, *a.default_value)) {
        Fail("Geometry default exceeds value type");
    }
    if (!native.value_type) {
        return;
    }
    if (type->members.empty()) {
        Fail("Geometry enum requires members");
    }
    std::map<std::string, unsigned> mapping;
    for (const auto &member : type->members) {
        if (!member.semantic_code || !ValidPropertyValue(a, member.value)) {
            Fail("Geometry enum requires valid semantic codes");
        }
        const auto code = *member.semantic_code;
        const auto [found, added] = mapping.emplace(std::get<std::string>(member.value), code);
        if ((!added && found->second != code) ||
            (field.role == GeometryFieldRole::NeckShape
                 ? code > static_cast<unsigned>(contracts::PanelNeckShape::RoundedTriangle)
                 : code != 0)) {
            Fail("Invalid or ambiguous geometry enum mapping");
        }
    }
    if (a.default_value && !mapping.contains(std::get<std::string>(*a.default_value))) {
        Fail("Geometry default is not a registered enum member");
    }
}
} // namespace

void CatalogBuilder::AddGeometry(GeometryDescriptor descriptor)
{
    geometries_.push_back(std::move(descriptor));
}

const GeometryDescriptor *FrozenCatalog::FindGeometry(GeometryId id) const
{
    return id && id.value <= geometries_.size() ? &geometries_[id.value - 1] : nullptr;
}

GeometryId FrozenCatalog::Identity(const GeometryKey &key) const
{
    const auto found = geometry_ids_.find(key);
    return found == geometry_ids_.end() ? GeometryId{} : found->second;
}

const GeometryDescriptor *FrozenCatalog::FindGeometry(const GeometryKey &key) const
{
    return FindGeometry(Identity(key));
}

const GeometryDescriptor *FrozenCatalog::FindGeometry(std::string_view name) const
{
    const auto found = unique_geometries_.find(name);
    return found == unique_geometries_.end() ? nullptr : FindGeometry(found->second);
}

std::span<const GeometryDescriptor> FrozenCatalog::Geometries() const
{
    return geometries_;
}

void CatalogBuilder::FreezeGeometries(FrozenCatalog &catalog) const
{
    if (geometries_.size() > 4096) {
        Fail("Geometry budget exceeded");
    }
    catalog.geometries_ = geometries_;
    std::set<std::pair<ModuleId, std::string>> names;
    for (std::size_t i = 0; i < geometries_.size(); ++i) {
        const auto &descriptor = geometries_[i];
        Dependency(catalog, descriptor.key.module, descriptor.key.module);
        if (!descriptor.key.symbol.value || !Identifier(descriptor.name) ||
            static_cast<unsigned>(descriptor.strategy) >
                static_cast<unsigned>(GeometryStrategy::AttachedPanel)) {
            Fail("Invalid geometry descriptor");
        }
        if (!names.emplace(descriptor.key.module, descriptor.name).second ||
            catalog.FindType(descriptor.key.module, descriptor.name) ||
            catalog.FindValueType(descriptor.key.module, descriptor.name) ||
            std::any_of(catalog.Extensions().begin(), catalog.Extensions().end(),
                        [&descriptor](const auto &item) {
                            return item.key.module == descriptor.key.module &&
                                   item.name == descriptor.name;
                        })) {
            Fail("Duplicate geometry export", CatalogErrorCode::Duplicate);
        }
        const auto &native = NativeGeometryDescriptor(descriptor.strategy);
        if (descriptor.fields.size() != native.fields.size() ||
            (native.kinds.empty() != descriptor.kinds.empty()) || descriptor.recipes.size() > 128 ||
            (descriptor.strategy != GeometryStrategy::Contour && !descriptor.recipes.empty())) {
            Fail("Incomplete geometry schema");
        }
        std::set<Kind> kinds;
        for (const auto kind : descriptor.kinds) {
            if (!kinds.insert(kind).second ||
                std::find(native.kinds.begin(), native.kinds.end(), kind) == native.kinds.end() ||
                !catalog.SupportsContour(kind)) {
                Fail("Geometry kind exceeds native capability");
            }
        }
        std::set<GeometryFieldRole> roles;
        std::set<std::string> fields;
        for (const auto &field : descriptor.fields) {
            if (!roles.insert(field.role).second || !fields.insert(field.name).second) {
                Fail("Duplicate geometry field", CatalogErrorCode::Duplicate);
            }
            const auto base =
                std::find_if(native.fields.begin(), native.fields.end(),
                             [&field](const auto &item) { return item.role == field.role; });
            if (base == native.fields.end()) {
                Fail("Unknown geometry field role");
            }
            ValidateField(field, *base, catalog);
            if (field.value_type) {
                Dependency(catalog, descriptor.key.module, field.value_type->module);
            }
        }
        const GeometryId id{static_cast<std::uint32_t>(i + 1)};
        if (!catalog.geometry_ids_.emplace(descriptor.key, id).second) {
            Fail("Duplicate geometry identity", CatalogErrorCode::Duplicate);
        }
        const auto [found, added] = catalog.unique_geometries_.emplace(descriptor.name, id);
        if (!added) {
            found->second = {};
        }
    }
    for (const auto &descriptor : geometries_) {
        std::set<GeometryKey> keys;
        std::set<std::string> recipe_names;
        for (const auto &key : descriptor.recipes) {
            Dependency(catalog, descriptor.key.module, key.module);
            const auto *recipe = catalog.FindGeometry(key);
            if (!recipe || recipe->strategy != GeometryStrategy::AttachedPanel) {
                Fail("Missing native recipe", CatalogErrorCode::MissingReference);
            }
            if (!keys.insert(key).second || !recipe_names.insert(recipe->name).second) {
                Fail("Duplicate or ambiguous recipe", CatalogErrorCode::Duplicate);
            }
            for (const auto &field : descriptor.fields) {
                if (field.role == GeometryFieldRole::Recipe &&
                    std::any_of(recipe->fields.begin(), recipe->fields.end(),
                                [&field](const auto &item) { return item.name == field.name; })) {
                    Fail("Recipe field collides with selector");
                }
            }
        }
    }
}
} // namespace prism::runtime
