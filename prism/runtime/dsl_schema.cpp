#include "prism/runtime/dsl_schema.hpp"
#include <algorithm>

namespace prism::runtime {

const PropertyDescriptor *FindProperty(std::string_view name)
{
    return StandardDslCatalog()->FindProperty(name);
}

const PropertyDescriptor *FindProperty(DslProperty target)
{
    return StandardDslCatalog()->FindProperty(target);
}

const TypeDescriptor *FindComponent(std::string_view name)
{
    return StandardDslCatalog()->FindType(name);
}

bool SupportsTransition(Kind kind, DslProperty target)
{
    const auto *property = FindProperty(target);
    return property &&
           std::find(property->transition_kinds.begin(), property->transition_kinds.end(), kind) !=
               property->transition_kinds.end();
}

bool SupportsState(Kind kind, DslProperty target)
{
    const auto *property = FindProperty(target);
    return property && std::find(property->state_kinds.begin(), property->state_kinds.end(),
                                 kind) != property->state_kinds.end();
}

bool SupportsContour(Kind kind)
{
    return StandardDslCatalog()->SupportsContour(kind);
}

bool ValidPropertyValue(DslProperty target, const PropertyValue &value)
{
    const auto *property = FindProperty(target);
    return property && ValidPropertyValue(*property, value);
}
} // namespace prism::runtime
