#pragma once
#include "prism/runtime/dsl_catalog.hpp"
#include "prism/ui/ui_schema.hpp"
#include <string_view>

namespace prism::runtime {
constexpr PropertyMask PropertyBit(DslProperty id) noexcept
{
    return PropertyMask::Bit(id);
}

constexpr std::uint64_t KindBit(Kind kind) noexcept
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
