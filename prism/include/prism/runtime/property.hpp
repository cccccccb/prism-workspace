#pragma once
#include "prism/contracts/display_list.hpp"
#include "prism/contracts/gradient.hpp"
#include "prism/ui/ui_enums.hpp"

#include <cstdint>
#include <string>
#include <variant>

namespace prism::runtime {
using Dirty = prism::ui::DirtyFlags;

constexpr bool Has(Dirty value, Dirty bit) noexcept
{
    return prism::ui::HasDirty(value, bit);
}

using DslProperty = prism::ui::PropId;
using PropertyMask = prism::ui::PropertyMask;

using PropertyValue =
    std::variant<double, bool, std::string, contracts::Color, contracts::ResourceId>;

struct PropertyAssignment {
    DslProperty id;
    PropertyValue value;

    bool operator==(const PropertyAssignment &) const = default;
};

struct PropertyBinding {
    std::string name;
    DslProperty target;
};

struct ThemeRef {
    std::string name;
    DslProperty target{DslProperty::Width};

    bool operator==(const ThemeRef &) const = default;
};

struct GradientTemplateRef {
    contracts::GradientTemplate gradient;
    DslProperty target{DslProperty::Width};

    bool operator==(const GradientTemplateRef &) const = default;
};

struct RemountKeyRef {
    std::uint64_t remount_key{0};

    bool operator==(const RemountKeyRef &) const = default;
};

struct NodePatch {
    std::uint64_t source_key{0};
    DslProperty property{DslProperty::Width};
    std::variant<PropertyValue, ThemeRef, GradientTemplateRef, RemountKeyRef> value;
};
} // namespace prism::runtime
