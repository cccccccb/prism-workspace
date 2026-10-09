#pragma once

#include <compare>
#include <cstdint>
#include <string>

namespace prism::runtime {

struct ModuleId {
    std::string value;
    auto operator<=>(const ModuleId &) const = default;
};

struct StableSymbolId {
    std::uint64_t value{};
    auto operator<=>(const StableSymbolId &) const = default;
};

template <typename Tag> struct CatalogId {
    std::uint32_t value{};

    explicit operator bool() const noexcept
    {
        return value != 0;
    }

    auto operator<=>(const CatalogId &) const = default;
};

using TypeId = CatalogId<struct DslTypeTag>;
using PropertyId = CatalogId<struct DslPropertyTag>;

template <typename Tag> struct SymbolKey {
    ModuleId module;
    StableSymbolId symbol;
    auto operator<=>(const SymbolKey &) const = default;
};

using TypeKey = SymbolKey<struct DslTypeKeyTag>;
using PropertyKey = SymbolKey<struct DslPropertyKeyTag>;

} // namespace prism::runtime
