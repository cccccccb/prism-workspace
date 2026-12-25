#pragma once

#include <string>

namespace prism::runtime {

// Declarative axis-magnification wave specification for HStack/VStack containers.
struct MagnifySpec {
    bool enabled{false};
    double scale{1.5};
    double lift{0.0};
    double radius{120.0};
    std::string motion;

    bool Active() const noexcept
    {
        return enabled && !motion.empty() && (scale > 1.0 + 1e-4 || lift != 0.0) && radius > 0.0;
    }

    bool operator==(const MagnifySpec &) const = default;
};

} // namespace prism::runtime
