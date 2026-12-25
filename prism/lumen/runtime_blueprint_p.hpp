#pragma once

#include "prism/contracts/gradient.hpp"
#include "prism/ir/compiled_package_ir.hpp"
#include "prism/lumen/runtime.hpp"
#include "prism/runtime/property.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace prism::lumen::detail {

std::optional<runtime::DslProperty> MapPropId(ir::PropId id) noexcept;
contracts::Color UnpackColor(std::uint32_t rgba) noexcept;
std::optional<contracts::GradientTemplate>
MaterializeGradientTemplate(const ir::CompiledPackageIR &ir, std::uint32_t gradient_id);
std::string NormalizePropString(runtime::DslProperty prop, std::string value);
std::uint64_t MakeNodeSourceKey(std::uint32_t template_node, bool has_row, std::uint32_t list_slot,
                                std::int64_t row_key) noexcept;
std::uint64_t HashKeyValue(const RuntimeValue &value) noexcept;
std::int64_t EvaluateRowKey(const ir::CompiledPackageIR &ir, const StateStore &state,
                            const ir::KeyedListDesc &list_desc, const StructRow &row,
                            std::size_t fallback_index) noexcept;

} // namespace prism::lumen::detail
