#pragma once
#include "prism/runtime/region_transaction.hpp"

namespace prism::runtime {
// A shaping callback may reference an SDK owner. Borrow it only for a checked,
// synchronous projection; never retain it in a candidate between owner turns.
class PreparedRegionTransaction::ShapingScope {
public:
    ShapingScope(PreparedRegionTransaction &, const Scene &);
    ~ShapingScope();
    ShapingScope(const ShapingScope &) = delete;
    ShapingScope &operator=(const ShapingScope &) = delete;

private:
    Scene &candidate_;
};
} // namespace prism::runtime
