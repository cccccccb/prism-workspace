#pragma once

#include "prism/contracts/gradient.hpp"
#include "prism/ir/compiled_package_ir.hpp"
#include "prism/lumen/runtime.hpp"
#include "prism/runtime/blueprint.hpp"
#include "prism/runtime/property.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace prism::lumen::detail {

std::optional<runtime::DslProperty> MapPropId(ir::PropId id) noexcept;
contracts::Color UnpackColor(std::uint32_t rgba) noexcept;
std::optional<contracts::GradientTemplate>
MaterializeGradientTemplate(const ir::CompiledPackageIR &ir, std::uint32_t gradient_id);
std::string NormalizePropString(runtime::DslProperty prop, std::string value);
std::uint64_t MakeNodeSourceKey(std::uint32_t template_node, bool has_row, std::uint32_t list_slot,
                                std::int64_t row_key) noexcept;
std::uint64_t MakeNestedNodeSourceKey(std::uint32_t template_node,
                                      std::span<const LoopRowLocator> row_path,
                                      std::uint32_t innermost_list_slot) noexcept;
std::uint64_t HashKeyValue(const RuntimeValue &value) noexcept;
std::int64_t EvaluateRowKey(const ir::CompiledPackageIR &ir, const StateStore &state,
                            const ModelProjectionCache *models, const ir::KeyedListDesc &list_desc,
                            const StructRow &row, std::size_t fallback_index,
                            std::size_t row_index = 0, std::size_t row_count = 0,
                            std::span<const LoopEvalFrame> outer_frames = {}) noexcept;
const ListValue *ResolveListRows(const ir::CompiledPackageIR &ir, const StateStore &state,
                                 const ModelProjectionCache *models,
                                 const ir::KeyedListDesc &list_desc,
                                 std::span<const LoopEvalFrame> outer_frames = {}) noexcept;
void MaterializeNodeBehaviors(const ir::CompiledPackageIR &ir, const ir::TemplateNode &node,
                              runtime::Blueprint &bp, bool has_item_context,
                              std::uint32_t item_list_index, std::uint32_t item_list_slot,
                              std::int64_t item_row_key);

} // namespace prism::lumen::detail
