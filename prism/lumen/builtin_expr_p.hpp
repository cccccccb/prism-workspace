#pragma once

#include "prism/ir/compiled_package_ir.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace prism::lumen {

struct BuiltinExprSpec {
    std::string_view name;
    ir::BuiltinFn fn;
    std::uint8_t min_args;
    std::uint8_t max_args;
    ir::ValueType return_type;
    std::array<ir::ValueType, 5> arg_types;
};

inline constexpr std::array<BuiltinExprSpec, static_cast<std::size_t>(ir::BuiltinFn::Count)>
    kBuiltinExprSpecs = {{
        {"min",
         ir::BuiltinFn::Min,
         2,
         2,
         ir::ValueType::Number,
         {ir::ValueType::Number, ir::ValueType::Number, ir::ValueType::Void, ir::ValueType::Void,
          ir::ValueType::Void}},
        {"max",
         ir::BuiltinFn::Max,
         2,
         2,
         ir::ValueType::Number,
         {ir::ValueType::Number, ir::ValueType::Number, ir::ValueType::Void, ir::ValueType::Void,
          ir::ValueType::Void}},
        {"clamp",
         ir::BuiltinFn::Clamp,
         3,
         3,
         ir::ValueType::Number,
         {ir::ValueType::Number, ir::ValueType::Number, ir::ValueType::Number, ir::ValueType::Void,
          ir::ValueType::Void}},
        {"abs",
         ir::BuiltinFn::Abs,
         1,
         1,
         ir::ValueType::Number,
         {ir::ValueType::Number, ir::ValueType::Void, ir::ValueType::Void, ir::ValueType::Void,
          ir::ValueType::Void}},
        {"round",
         ir::BuiltinFn::Round,
         1,
         1,
         ir::ValueType::Number,
         {ir::ValueType::Number, ir::ValueType::Void, ir::ValueType::Void, ir::ValueType::Void,
          ir::ValueType::Void}},
        {"floor",
         ir::BuiltinFn::Floor,
         1,
         1,
         ir::ValueType::Number,
         {ir::ValueType::Number, ir::ValueType::Void, ir::ValueType::Void, ir::ValueType::Void,
          ir::ValueType::Void}},
        {"ceil",
         ir::BuiltinFn::Ceil,
         1,
         1,
         ir::ValueType::Number,
         {ir::ValueType::Number, ir::ValueType::Void, ir::ValueType::Void, ir::ValueType::Void,
          ir::ValueType::Void}},
        {"len",
         ir::BuiltinFn::Len,
         1,
         1,
         ir::ValueType::Number,
         {ir::ValueType::String, ir::ValueType::Void, ir::ValueType::Void, ir::ValueType::Void,
          ir::ValueType::Void}},
        {"empty",
         ir::BuiltinFn::Empty,
         1,
         1,
         ir::ValueType::Bool,
         {ir::ValueType::String, ir::ValueType::Void, ir::ValueType::Void, ir::ValueType::Void,
          ir::ValueType::Void}},
        {"format",
         ir::BuiltinFn::Format,
         1,
         2,
         ir::ValueType::String,
         {ir::ValueType::Void, ir::ValueType::Number, ir::ValueType::Void, ir::ValueType::Void,
          ir::ValueType::Void}},
        {"alpha",
         ir::BuiltinFn::Alpha,
         2,
         2,
         ir::ValueType::Color,
         {ir::ValueType::Color, ir::ValueType::Number, ir::ValueType::Void, ir::ValueType::Void,
          ir::ValueType::Void}},
        {"sin",
         ir::BuiltinFn::Sin,
         1,
         1,
         ir::ValueType::Number,
         {ir::ValueType::Number, ir::ValueType::Void, ir::ValueType::Void, ir::ValueType::Void,
          ir::ValueType::Void}},
        {"cos",
         ir::BuiltinFn::Cos,
         1,
         1,
         ir::ValueType::Number,
         {ir::ValueType::Number, ir::ValueType::Void, ir::ValueType::Void, ir::ValueType::Void,
          ir::ValueType::Void}},
        {"tan",
         ir::BuiltinFn::Tan,
         1,
         1,
         ir::ValueType::Number,
         {ir::ValueType::Number, ir::ValueType::Void, ir::ValueType::Void, ir::ValueType::Void,
          ir::ValueType::Void}},
        {"sqrt",
         ir::BuiltinFn::Sqrt,
         1,
         1,
         ir::ValueType::Number,
         {ir::ValueType::Number, ir::ValueType::Void, ir::ValueType::Void, ir::ValueType::Void,
          ir::ValueType::Void}},
        {"pow",
         ir::BuiltinFn::Pow,
         2,
         2,
         ir::ValueType::Number,
         {ir::ValueType::Number, ir::ValueType::Number, ir::ValueType::Void, ir::ValueType::Void,
          ir::ValueType::Void}},
        {"exp",
         ir::BuiltinFn::Exp,
         1,
         1,
         ir::ValueType::Number,
         {ir::ValueType::Number, ir::ValueType::Void, ir::ValueType::Void, ir::ValueType::Void,
          ir::ValueType::Void}},
        {"lerp",
         ir::BuiltinFn::Lerp,
         3,
         3,
         ir::ValueType::Number,
         {ir::ValueType::Number, ir::ValueType::Number, ir::ValueType::Number, ir::ValueType::Void,
          ir::ValueType::Void}},
        {"smoothstep",
         ir::BuiltinFn::Smoothstep,
         3,
         3,
         ir::ValueType::Number,
         {ir::ValueType::Number, ir::ValueType::Number, ir::ValueType::Number, ir::ValueType::Void,
          ir::ValueType::Void}},
        {"remap",
         ir::BuiltinFn::Remap,
         5,
         5,
         ir::ValueType::Number,
         {ir::ValueType::Number, ir::ValueType::Number, ir::ValueType::Number,
          ir::ValueType::Number, ir::ValueType::Number}},
        {"sign",
         ir::BuiltinFn::Sign,
         1,
         1,
         ir::ValueType::Number,
         {ir::ValueType::Number, ir::ValueType::Void, ir::ValueType::Void, ir::ValueType::Void,
          ir::ValueType::Void}},
        {"contains",
         ir::BuiltinFn::Contains,
         2,
         2,
         ir::ValueType::Bool,
         {ir::ValueType::String, ir::ValueType::String, ir::ValueType::Void, ir::ValueType::Void,
          ir::ValueType::Void}},
        {"contains_ci",
         ir::BuiltinFn::ContainsCi,
         2,
         2,
         ir::ValueType::Bool,
         {ir::ValueType::String, ir::ValueType::String, ir::ValueType::Void, ir::ValueType::Void,
          ir::ValueType::Void}},
    }};

constexpr const BuiltinExprSpec *FindBuiltinExprSpec(std::string_view name) noexcept
{
    for (const auto &spec : kBuiltinExprSpecs) {
        if (spec.name == name) {
            return &spec;
        }
    }
    return nullptr;
}

constexpr std::uint32_t ApplyColorAlpha(std::uint32_t rgba, double opacity) noexcept
{
    const double clamped = opacity < 0.0 ? 0.0 : (opacity > 1.0 ? 1.0 : opacity);
    const std::uint32_t base_a = rgba & 0xFFU;
    const auto scaled = static_cast<std::uint32_t>(static_cast<double>(base_a) * clamped + 0.5);
    const std::uint32_t next_a = scaled > 255U ? 255U : scaled;
    return (rgba & 0xFFFFFF00U) | next_a;
}

} // namespace prism::lumen
