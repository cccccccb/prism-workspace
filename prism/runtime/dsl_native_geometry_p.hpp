#pragma once
#include "prism/runtime/dsl_geometry_catalog.hpp"

namespace prism::runtime {
const GeometryDescriptor &NativeGeometryDescriptor(GeometryStrategy);
bool NativeContourKind(Kind);
} // namespace prism::runtime
