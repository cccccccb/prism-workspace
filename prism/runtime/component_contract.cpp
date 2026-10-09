#include "prism/runtime/component_contract.hpp"
#include <algorithm>

namespace prism::runtime {
namespace {
std::uint64_t ValueBytes(const PropertyValue &value)
{
    const auto *text = std::get_if<std::string>(&value);
    return text ? text->capacity() : 0;
}

std::uint64_t ConstraintBytes(const RuntimeValueConstraint &constraint)
{
    std::uint64_t bytes = constraint.value.accepted_strings.capacity() * sizeof(std::string) +
                          constraint.members.capacity() * sizeof(PropertyValue);
    for (const auto &text : constraint.value.accepted_strings) {
        bytes += text.capacity();
    }
    if (constraint.value.default_value) {
        bytes += ValueBytes(*constraint.value.default_value);
    }
    for (const auto &member : constraint.members) {
        bytes += ValueBytes(member);
    }
    return bytes;
}
} // namespace

bool RuntimeValueConstraint::Accepts(const PropertyValue &input) const
{
    return ValidPropertyValue(value, input) &&
           (members.empty() || std::find(members.begin(), members.end(), input) != members.end());
}

std::uint64_t ComponentModelContract::RetainedBytes() const noexcept
{
    std::uint64_t bytes = sizeof(*this) + slots.capacity() * sizeof(ModelSlotContract) +
                          theme.capacity() * sizeof(ThemeValueConstraint);
    for (const auto &slot : slots) {
        bytes +=
            slot.name.capacity() + slot.constraints.capacity() * sizeof(RuntimeValueConstraint);
        if (slot.initial) {
            bytes += ValueBytes(*slot.initial);
        }
        for (const auto &constraint : slot.constraints) {
            bytes += ConstraintBytes(constraint);
        }
    }
    for (const auto &reference : theme) {
        bytes += reference.name.capacity() + ConstraintBytes(reference.constraint);
    }
    return bytes;
}

std::uint64_t ComponentTrace::RetainedBytes() const noexcept
{
    std::uint64_t bytes = sizeof(*this) + sources.capacity() * sizeof(compiler::SourceOrigin) +
                          instances.capacity() * sizeof(ComponentInstanceTrace);
    for (const auto &source : sources) {
        bytes += source.uri.capacity();
    }
    for (const auto &instance : instances) {
        bytes += instance.module.capacity() + instance.declaration.capacity() +
                 instance.node_path.capacity() * sizeof(std::size_t);
    }
    return bytes;
}
} // namespace prism::runtime
