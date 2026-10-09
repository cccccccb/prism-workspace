#include "dsl_native_domains_p.hpp"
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
        Fail("Missing domain module dependency", CatalogErrorCode::MissingReference);
    }
}

void Contract(const ValueContract &value, const ValueContract &native)
{
    if (!ValidValueContract(value) || value.type != native.type ||
        value.stored_type != native.stored_type || value.min_value < native.min_value ||
        value.max_value > native.max_value || (value.allow_zero && !native.allow_zero) ||
        !(value.sources & SourceBit(ValueSource::Literal)) || (value.sources & ~native.sources) ||
        value.string_limit > native.string_limit || (value.allow_empty && !native.allow_empty) ||
        value.default_value.has_value() != native.default_value.has_value()) {
        Fail("Domain field exceeds native contract");
    }
}

void ValueType(const FrozenCatalog &catalog, const ModuleId &owner,
               const std::optional<ValueTypeKey> &key, const ValueContract &contract,
               const std::optional<ValueTypeKey> &native_key, DomainFieldRole role)
{
    if (!key) {
        if (native_key) {
            Fail("Domain enum requires a registered value type");
        }
        return;
    }
    Dependency(catalog, owner, key->module);
    const auto *type = catalog.FindValueType(*key);
    if (!type || type->role != ValueTypeRole::Scalar ||
        type->contract.stored_type != contract.stored_type) {
        Fail("Missing domain value type", CatalogErrorCode::MissingReference);
    }
    if (contract.default_value && !ValidPropertyValue(type->contract, *contract.default_value)) {
        Fail("Domain default exceeds value type");
    }
    if (!native_key) {
        return;
    }
    const auto codes = NativeDomainCodes(role);
    if (codes.empty() || type->members.empty()) {
        Fail("Domain enum requires semantic members");
    }
    std::map<std::string, unsigned> values;
    for (const auto &member : type->members) {
        if (!member.semantic_code ||
            std::find(codes.begin(), codes.end(), *member.semantic_code) == codes.end() ||
            !ValidPropertyValue(contract, member.value)) {
            Fail("Invalid domain enum semantic mapping");
        }
        const auto [found, added] =
            values.emplace(std::get<std::string>(member.value), *member.semantic_code);
        if (!added && found->second != *member.semantic_code) {
            Fail("Ambiguous domain enum mapping");
        }
    }
}

void Field(const FrozenCatalog &catalog, const ModuleId &owner, const DomainFieldDescriptor &field,
           const DomainFieldDescriptor &native)
{
    if (!Identifier(field.name) || field.required != native.required || field.list != native.list ||
        field.max_items > native.max_items || (field.list && !field.max_items) ||
        field.selector != native.selector || field.cases.size() != native.cases.size() ||
        (field.selector && field.value_type)) {
        Fail("Incomplete domain field schema");
    }
    Contract(field.contract, native.contract);
    ValueType(catalog, owner, field.value_type, field.contract, native.value_type, field.role);
    std::set<unsigned> codes;
    for (const auto &item : field.cases) {
        const auto base =
            std::find_if(native.cases.begin(), native.cases.end(),
                         [&item](const auto &b) { return b.selector_code == item.selector_code; });
        if (!codes.insert(item.selector_code).second || base == native.cases.end()) {
            Fail("Unknown or duplicate domain field case");
        }
        Contract(item.contract, base->contract);
        ValueType(catalog, owner, item.value_type, item.contract, base->value_type, field.role);
    }
}
} // namespace

void CatalogBuilder::AddDomain(DomainDescriptor descriptor)
{
    domains_.push_back(std::move(descriptor));
}

const DomainDescriptor *FrozenCatalog::FindDomain(DomainId id) const
{
    return id && id.value <= domains_.size() ? &domains_[id.value - 1] : nullptr;
}

DomainId FrozenCatalog::Identity(const DomainKey &key) const
{
    const auto found = domain_ids_.find(key);
    return found == domain_ids_.end() ? DomainId{} : found->second;
}

const DomainDescriptor *FrozenCatalog::FindDomain(const DomainKey &key) const
{
    return FindDomain(Identity(key));
}

const DomainDescriptor *FrozenCatalog::FindDomain(std::string_view name) const
{
    const auto found = unique_domains_.find(name);
    return found == unique_domains_.end() ? nullptr : FindDomain(found->second);
}

std::span<const DomainDescriptor> FrozenCatalog::Domains() const
{
    return domains_;
}

void CatalogBuilder::FreezeDomains(FrozenCatalog &catalog) const
{
    if (domains_.size() > 4096) {
        Fail("Domain budget exceeded");
    }
    catalog.domains_ = domains_;
    std::set<std::pair<ModuleId, std::string>> names;
    for (std::size_t i = 0; i < domains_.size(); ++i) {
        const auto &descriptor = domains_[i];
        Dependency(catalog, descriptor.key.module, descriptor.key.module);
        if (!descriptor.key.symbol.value || !Identifier(descriptor.name)) {
            Fail("Invalid domain descriptor");
        }
        const auto duplicate_extension = std::any_of(
            catalog.Extensions().begin(), catalog.Extensions().end(),
            [&descriptor](const auto &item) {
                return item.key.module == descriptor.key.module && item.name == descriptor.name;
            });
        const auto duplicate_geometry = std::any_of(
            catalog.Geometries().begin(), catalog.Geometries().end(),
            [&descriptor](const auto &item) {
                return item.key.module == descriptor.key.module && item.name == descriptor.name;
            });
        if (!names.emplace(descriptor.key.module, descriptor.name).second ||
            catalog.FindType(descriptor.key.module, descriptor.name) ||
            catalog.FindValueType(descriptor.key.module, descriptor.name) || duplicate_extension ||
            duplicate_geometry) {
            Fail("Duplicate domain export", CatalogErrorCode::Duplicate);
        }
        const auto &native = NativeDomainDescriptor(descriptor.strategy);
        if (descriptor.root != native.root || descriptor.fields.size() != native.fields.size() ||
            descriptor.max_children > native.max_children ||
            descriptor.positional != native.positional) {
            Fail("Incomplete domain declaration schema");
        }
        std::set<DomainStrategy> children;
        for (const auto child : descriptor.children) {
            if (!children.insert(child).second ||
                std::find(native.children.begin(), native.children.end(), child) ==
                    native.children.end()) {
                Fail("Domain child exceeds native capability");
            }
        }
        std::set<DomainFieldRole> roles;
        std::set<std::string> fields;
        for (const auto &field : descriptor.fields) {
            const auto base =
                std::find_if(native.fields.begin(), native.fields.end(),
                             [&field](const auto &item) { return field.role == item.role; });
            if (!roles.insert(field.role).second || !fields.insert(field.name).second ||
                base == native.fields.end()) {
                Fail("Duplicate or unknown domain field role");
            }
            Field(catalog, descriptor.key.module, field, *base);
        }
        const DomainId id{static_cast<unsigned>(i + 1)};
        if (!catalog.domain_ids_.emplace(descriptor.key, id).second) {
            Fail("Duplicate domain identity", CatalogErrorCode::Duplicate);
        }
        const auto [found, added] = catalog.unique_domains_.emplace(descriptor.name, id);
        if (!added) {
            found->second = {};
        }
    }
}
} // namespace prism::runtime
