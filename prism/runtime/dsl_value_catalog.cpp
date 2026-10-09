#include "prism/runtime/dsl_catalog.hpp"
#include <algorithm>
#include <set>
#include <utility>

namespace prism::runtime {
namespace {
bool Identifier(std::string_view name)
{
    if (name.empty()) {
        return false;
    }
    for (std::size_t i = 0; i < name.size(); ++i) {
        const char c = name[i];
        if (!(c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (i && c >= '0' && c <= '9'))) {
            return false;
        }
    }
    return true;
}

[[noreturn]] void Invalid(std::string message)
{
    throw CatalogError(CatalogErrorCode::InvalidDescriptor, std::move(message));
}
} // namespace

const ValueTypeDescriptor *FrozenCatalog::FindValueType(ValueTypeId id) const
{
    return id && id.value <= value_types_.size() ? &value_types_[id.value - 1] : nullptr;
}

ValueTypeId FrozenCatalog::Identity(const ValueTypeKey &key) const
{
    const auto found = value_type_ids_.find(key);
    return found == value_type_ids_.end() ? ValueTypeId{} : found->second;
}

const ValueTypeDescriptor *FrozenCatalog::FindValueType(const ValueTypeKey &key) const
{
    return FindValueType(Identity(key));
}

const ValueTypeDescriptor *FrozenCatalog::FindValueType(const ModuleId &module,
                                                        std::string_view name) const
{
    const auto found = value_type_names_.find({module, std::string(name)});
    return found == value_type_names_.end() ? nullptr : FindValueType(found->second);
}

std::span<const ValueTypeDescriptor> FrozenCatalog::ValueTypes() const
{
    return value_types_;
}

void CatalogBuilder::AddValueType(ValueTypeDescriptor type)
{
    value_types_.push_back(std::move(type));
}

void CatalogBuilder::FreezeValueTypes(FrozenCatalog &catalog) const
{
    if (value_types_.size() > 4096) {
        Invalid("Value type budget exceeded");
    }
    catalog.value_types_ = value_types_;
    for (std::size_t i = 0; i < value_types_.size(); ++i) {
        const auto &type = value_types_[i];
        const auto module =
            std::find_if(modules_.begin(), modules_.end(), [&type](const ModuleDescriptor &item) {
                return item.id == type.key.module;
            });
        if (module == modules_.end()) {
            throw CatalogError(CatalogErrorCode::MissingReference,
                               "Value type module is not registered");
        }
        if (!type.key.symbol.value || !Identifier(type.name) || type.name.size() > 128 ||
            !ValidValueContract(type.contract) || type.members.size() > 4096 ||
            (type.role != ValueTypeRole::Scalar && type.role != ValueTypeRole::Nodes) ||
            (type.role == ValueTypeRole::Nodes &&
             (!type.members.empty() || type.contract.default_value))) {
            Invalid("Invalid value type: " + type.name);
        }
        std::set<std::string> names;
        for (const auto &member : type.members) {
            if (!Identifier(member.name) || member.name.size() > 128 ||
                !ValidPropertyValue(type.contract, member.value)) {
                Invalid("Invalid enum member: " + type.name);
            }
            if (!names.insert(member.name).second) {
                throw CatalogError(CatalogErrorCode::Duplicate, "Duplicate enum member");
            }
        }
        if (!type.members.empty() && type.contract.default_value &&
            std::none_of(type.members.begin(), type.members.end(),
                         [&type](const EnumMemberDescriptor &member) {
                             return member.value == *type.contract.default_value;
                         })) {
            Invalid("Enum default is not a registered member: " + type.name);
        }
        const ValueTypeId id{static_cast<std::uint32_t>(i + 1)};
        if (std::any_of(types_.begin(), types_.end(),
                        [&type](const TypeDescriptor &item) {
                            return item.key.module == type.key.module && item.name == type.name;
                        }) ||
            !catalog.value_type_ids_.emplace(type.key, id).second ||
            !catalog.value_type_names_.emplace(std::make_pair(type.key.module, type.name), id)
                 .second) {
            throw CatalogError(CatalogErrorCode::Duplicate, "Duplicate value type: " + type.name);
        }
    }
}
} // namespace prism::runtime
