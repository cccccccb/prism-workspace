#include "dsl_native_extensions_p.hpp"
#include "prism/runtime/dsl_catalog.hpp"
#include <algorithm>
#include <cmath>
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
        const auto c = text[i];
        if (!(c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (i && c >= '0' && c <= '9'))) {
            return false;
        }
    }
    return true;
}

bool Subset(const ValueContract &value, const ValueContract &native)
{
    return value.type == native.type && value.stored_type == native.stored_type &&
           value.min_value >= native.min_value && value.max_value <= native.max_value &&
           (!value.allow_zero || native.allow_zero) && !(value.sources & ~native.sources) &&
           value.string_limit <= native.string_limit && (!value.allow_empty || native.allow_empty);
}

void ValidateField(const ExtensionFieldDescriptor &field, const ExtensionFieldDescriptor &native,
                   const FrozenCatalog &catalog)
{
    if (!Identifier(field.name) || !ValidValueContract(field.contract) ||
        !Subset(field.contract, native.contract) || field.required != native.required ||
        (native.integer && !field.integer) ||
        (field.integer && field.contract.stored_type != StoredValueType::Number) ||
        (native.contract.default_value && !field.contract.default_value) ||
        (field.integer && field.contract.default_value &&
         std::trunc(std::get<double>(*field.contract.default_value)) !=
             std::get<double>(*field.contract.default_value))) {
        Fail("Extension field exceeds native contract: " + field.name);
    }
    if (native.value_type && !field.value_type) {
        Fail("Extension enum field requires a registered value type");
    }
    if (!field.value_type) {
        return;
    }

    const auto *type = catalog.FindValueType(*field.value_type);
    if (!type || type->role != ValueTypeRole::Scalar ||
        type->contract.stored_type != field.contract.stored_type ||
        (field.contract.sources & ~type->contract.sources)) {
        Fail("Missing extension value type", CatalogErrorCode::MissingReference);
    }
    if (!native.value_type) {
        return;
    }
    if (type->members.empty()) {
        Fail("Extension enum requires members");
    }
    std::map<std::string, unsigned> semantic_values;
    for (const auto &member : type->members) {
        if (!member.semantic_code || !ValidPropertyValue(field.contract, member.value)) {
            Fail("Extension enum has no valid semantic mapping");
        }
        const auto code = *member.semantic_code;
        const auto [stored, added] =
            semantic_values.emplace(std::get<std::string>(member.value), code);
        if (!added && stored->second != code) {
            Fail("Ambiguous enum semantic mapping");
        }
        switch (field.role) {
        case ExtensionFieldRole::Condition:
            if (!ValidStateCondition(static_cast<StateCondition>(code))) {
                Fail("Invalid state condition mapping");
            }
            break;
        case ExtensionFieldRole::Scope:
            if (code != 0) {
                Fail("Unsupported state scope");
            }
            break;
        case ExtensionFieldRole::Easing:
            if (code > static_cast<unsigned>(animation::Easing::EaseInOutCubic)) {
                Fail("Invalid easing mapping");
            }
            break;
        default:
            Fail("Unsupported enum field role");
        }
    }
}
} // namespace

void CatalogBuilder::AddExtension(ExtensionDescriptor extension)
{
    extensions_.push_back(std::move(extension));
}

const ExtensionDescriptor *FrozenCatalog::FindExtension(ExtensionId id) const
{
    return id && id.value <= extensions_.size() ? &extensions_[id.value - 1] : nullptr;
}

ExtensionId FrozenCatalog::Identity(const ExtensionKey &key) const
{
    const auto found = extension_ids_.find(key);
    return found == extension_ids_.end() ? ExtensionId{} : found->second;
}

const ExtensionDescriptor *FrozenCatalog::FindExtension(const ExtensionKey &key) const
{
    return FindExtension(Identity(key));
}

const ExtensionDescriptor *FrozenCatalog::FindExtension(std::string_view name) const
{
    const auto found = unique_extensions_.find(name);
    return found == unique_extensions_.end() ? nullptr : FindExtension(found->second);
}

std::span<const ExtensionDescriptor> FrozenCatalog::Extensions() const
{
    return extensions_;
}

void CatalogBuilder::FreezeExtensions(FrozenCatalog &catalog) const
{
    if (extensions_.size() > 4096) {
        Fail("Extension budget exceeded");
    }
    catalog.extensions_ = extensions_;
    std::set<std::pair<ModuleId, std::string>> names;
    for (std::size_t i = 0; i < extensions_.size(); ++i) {
        const auto &extension = extensions_[i];
        const auto module =
            std::find_if(modules_.begin(), modules_.end(), [&extension](const auto &item) {
                return item.id == extension.key.module;
            });
        if (module == modules_.end()) {
            Fail("Missing extension module", CatalogErrorCode::MissingReference);
        }
        if (!extension.key.symbol.value || !Identifier(extension.name) || extension.kinds.empty() ||
            extension.fields.size() > 16 ||
            static_cast<unsigned>(extension.strategy) >
                static_cast<unsigned>(ExtensionStrategy::Gesture)) {
            Fail("Invalid extension descriptor");
        }
        if (!names.emplace(extension.key.module, extension.name).second ||
            catalog.FindType(extension.key.module, extension.name) ||
            catalog.FindValueType(extension.key.module, extension.name)) {
            Fail("Duplicate extension export", CatalogErrorCode::Duplicate);
        }

        const auto &native = NativeExtensionDescriptor(extension.strategy);
        std::set<Kind> kinds;
        for (const auto kind : extension.kinds) {
            if (!kinds.insert(kind).second ||
                std::find(native.kinds.begin(), native.kinds.end(), kind) == native.kinds.end()) {
                Fail("Extension kind exceeds native strategy");
            }
        }
        std::set<ExtensionFieldRole> roles;
        std::set<std::string> fields;
        for (const auto &field : extension.fields) {
            if (!roles.insert(field.role).second || !fields.insert(field.name).second) {
                Fail("Duplicate extension field", CatalogErrorCode::Duplicate);
            }
            const auto base =
                std::find_if(native.fields.begin(), native.fields.end(),
                             [&field](const auto &item) { return item.role == field.role; });
            if (base == native.fields.end()) {
                Fail("Unknown extension field role");
            }
            ValidateField(field, *base, catalog);
            if (field.value_type && field.value_type->module != extension.key.module &&
                std::find(module->dependencies.begin(), module->dependencies.end(),
                          field.value_type->module) == module->dependencies.end()) {
                Fail("Undeclared extension value dependency", CatalogErrorCode::MissingReference);
            }
        }
        if (roles.size() != native.fields.size()) {
            Fail("Incomplete native extension schema");
        }
        const ExtensionId id{static_cast<std::uint32_t>(i + 1)};
        if (!catalog.extension_ids_.emplace(extension.key, id).second) {
            Fail("Duplicate extension identity", CatalogErrorCode::Duplicate);
        }
        const auto [found, added] = catalog.unique_extensions_.emplace(extension.name, id);
        if (!added) {
            found->second = {};
        }
    }
}
} // namespace prism::runtime
