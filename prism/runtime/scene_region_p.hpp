#pragma once
#include "prism/runtime/layout_engine.hpp"
#include "prism/runtime/region_transaction.hpp"

namespace prism::runtime {
struct PreparedRegionTransaction::LayoutPreparation {
    enum class Phase { Capture, Compute, Apply, Done };
    Phase phase{Phase::Capture};
    std::size_t cursor{};
    SceneSnapshot snapshot;
    std::unique_ptr<LayoutWork> work;
};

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
