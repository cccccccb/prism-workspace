#pragma once
#include "prism/runtime/blueprint.hpp"
#include "prism/runtime/dsl_identity.hpp"
#include "prism/runtime/dsl_value_catalog.hpp"
#include <optional>
#include <string>
#include <vector>

namespace prism::runtime {
using GeometryId = CatalogId<struct DslGeometryTag>;
using GeometryKey = SymbolKey<struct DslGeometryKeyTag>;
enum class GeometryStrategy { Contour, Move, Line, Cubic, AttachedPanel };
enum class GeometryFieldRole {
    Space,
    Recipe,
    X,
    Y,
    Control1X,
    Control1Y,
    Control2X,
    Control2Y,
    Radius,
    NeckWidth,
    NeckHeight,
    Fallback,
    NeckShape
};

struct GeometryFieldDescriptor {
    std::string name;
    GeometryFieldRole role;
    ValueContract contract;
    std::optional<ValueTypeKey> value_type;
    bool required{};
};

struct GeometryDescriptor {
    GeometryKey key;
    std::string name;
    GeometryStrategy strategy;
    std::vector<Kind> kinds;
    std::vector<GeometryFieldDescriptor> fields;
    // Only Contour declares selectable recipes. These are semantic identities.
    std::vector<GeometryKey> recipes;
};
} // namespace prism::runtime
