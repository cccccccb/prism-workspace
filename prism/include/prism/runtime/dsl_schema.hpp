#pragma once
#include "prism/runtime/dsl_catalog.hpp"
#include <string_view>

namespace prism::runtime {
// This limit belongs only to the current native Scene lowering, not the Catalog.
static_assert(static_cast<unsigned>(DslProperty::Last) < 64);

constexpr std::uint64_t PropertyBit(DslProperty id)
{
    return 1ULL << static_cast<unsigned>(id);
}

constexpr std::uint64_t KindBit(Kind kind)
{
    return 1ULL << static_cast<unsigned>(kind);
}

const PropertyDescriptor *FindProperty(std::string_view name);
const PropertyDescriptor *FindProperty(DslProperty target);
const TypeDescriptor *FindComponent(std::string_view name);
bool ValidPropertyValue(DslProperty target, const PropertyValue &value);
bool SupportsTransition(Kind kind, DslProperty property);
bool SupportsState(Kind kind, DslProperty property);
bool SupportsContour(Kind kind);
} // namespace prism::runtime
