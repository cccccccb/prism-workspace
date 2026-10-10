#pragma once
#include "prism/runtime/dsl_component_expansion.hpp"
#include "prism/runtime/load_plan.hpp"
#include "prism/runtime/prepared_component.hpp"

namespace prism::runtime {
struct ComponentPreparationLimits {
    std::size_t nodes{8192};
    std::size_t depth{64};
    std::uint64_t retained_bytes{32 * 1024 * 1024};
};

// Pure CPU lowering by resolved identities. No reparsing, IO or live resources.
PreparedComponent PrepareExpandedComponent(ExpandedComponentLease, std::stop_token stop = {},
                                           ComponentPreparationLimits limits = {});
PreparedLayout PrepareExpandedLayout(ExpandedComponentLease, std::stop_token stop = {},
                                     ComponentPreparationLimits limits = {});
} // namespace prism::runtime
