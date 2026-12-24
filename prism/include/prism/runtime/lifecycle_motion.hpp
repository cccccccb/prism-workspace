#pragma once

#include "prism/runtime/property.hpp"

#include <string>
#include <vector>

namespace prism::runtime {

// Presentation-only pose for declarative enter/exit lifecycle transitions.
// Properties are validated at compile time against Visual transform metadata.
struct LifecyclePose {
    std::vector<PropertyAssignment> properties;
    std::string motion;

    bool Empty() const noexcept
    {
        return properties.empty();
    }

    bool operator==(const LifecyclePose &) const = default;
};

} // namespace prism::runtime
