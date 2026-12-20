#pragma once

#include "prism/ir/compiled_package_ir.hpp"
#include "prism/lumen/runtime.hpp"
#include "prism/runtime/property.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace prism::lumen::detail {

std::optional<runtime::DslProperty> MapPropId(ir::PropId id) noexcept;
contracts::Color UnpackColor(std::uint32_t rgba) noexcept;
std::string NormalizePropString(runtime::DslProperty prop, std::string value);
std::uint64_t MakeNodeSourceKey(std::uint32_t template_node, bool has_row, std::uint32_t list_slot,
                                std::int64_t row_key) noexcept;

} // namespace prism::lumen::detail
