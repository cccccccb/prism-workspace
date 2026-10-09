#include "dsl_native_extensions_p.hpp"
#include "dsl_native_properties_p.hpp"
#include "prism/runtime/dsl_catalog.hpp"
#include <algorithm>
#include <array>
#include <set>
#include <stdexcept>
#include <utility>

namespace prism::runtime {
namespace {
ExtensionFieldDescriptor Text(std::string name, ExtensionFieldRole role, bool required = false,
                              std::size_t limit = 128)
{
    ExtensionFieldDescriptor field;
    field.name = std::move(name);
    field.role = role;
    field.required = required;
    field.contract.type = DslValueType::String;
    field.contract.stored_type = StoredValueType::String;
    field.contract.sources = SourceBit(ValueSource::Literal);
    field.contract.allow_empty = false;
    field.contract.string_limit = limit;
    return field;
}

ExtensionFieldDescriptor Number(std::string name, ExtensionFieldRole role, double maximum,
                                bool required = false)
{
    auto field = Text(std::move(name), role, required);
    field.contract = ValueContract{};
    field.contract.sources = SourceBit(ValueSource::Literal);
    field.contract.max_value = maximum;
    return field;
}

ExtensionFieldDescriptor EnumField(std::string name, ExtensionFieldRole role, unsigned symbol)
{
    auto field = Text(std::move(name), role, true);
    field.value_type = ValueTypeKey{{"Prism.Core"}, {symbol}};
    return field;
}

std::vector<Kind> AnimatedKinds(bool state)
{
    std::set<Kind> kinds;
    for (unsigned i = 0; i <= static_cast<unsigned>(DslProperty::Last); ++i) {
        if (const auto *property = NativePropertyDescriptor(static_cast<DslProperty>(i))) {
            const auto &supported = state ? property->state_kinds : property->transition_kinds;
            kinds.insert(supported.begin(), supported.end());
        }
    }
    return {kinds.begin(), kinds.end()};
}

std::array<ExtensionDescriptor, 3> Descriptors()
{
    auto duration = Number("durationMs", ExtensionFieldRole::Duration, 10000);
    duration.integer = true;
    auto easing = EnumField("easing", ExtensionFieldRole::Easing, 22);
    easing.required = false;
    auto threshold = Number("threshold", ExtensionFieldRole::Threshold, 1024);
    threshold.contract.default_value = 6.0;
    return {{{{{"Prism.Controls"}, {1}},
              "state",
              ExtensionStrategy::State,
              AnimatedKinds(true),
              {EnumField("when", ExtensionFieldRole::Condition, 20),
               EnumField("scope", ExtensionFieldRole::Scope, 21)}},
             {{{"Prism.Controls"}, {2}},
              "transition",
              ExtensionStrategy::Transition,
              AnimatedKinds(false),
              {Text("property", ExtensionFieldRole::Property, true), duration, easing,
               Text("motion", ExtensionFieldRole::Motion)}},
             {{{"Prism.Controls"}, {3}},
              "gesture",
              ExtensionStrategy::Gesture,
              {Kind::InteractionTarget},
              {Text("action", ExtensionFieldRole::Action, true), threshold}}}};
}

void RegisterEnum(CatalogBuilder &builder, unsigned symbol, std::string name,
                  std::vector<EnumMemberDescriptor> members)
{
    ValueTypeDescriptor type;
    type.key = {{"Prism.Core"}, {symbol}};
    type.name = std::move(name);
    type.contract = Text({}, ExtensionFieldRole::Condition).contract;
    type.members = std::move(members);
    for (const auto &member : type.members) {
        type.contract.accepted_strings.push_back(std::get<std::string>(member.value));
    }
    builder.AddValueType(std::move(type));
}
} // namespace

const ExtensionDescriptor &NativeExtensionDescriptor(ExtensionStrategy strategy)
{
    static const auto descriptors = Descriptors();
    const auto index = static_cast<std::size_t>(strategy);
    if (index >= descriptors.size()) {
        throw std::invalid_argument("Unknown extension strategy");
    }
    return descriptors[index];
}

void RegisterStandardExtensions(CatalogBuilder &builder)
{
    RegisterEnum(
        builder, 20, "StateCondition",
        {{"hovered", std::string{"hovered"}, static_cast<unsigned>(StateCondition::Hovered)},
         {"pressed", std::string{"pressed"}, static_cast<unsigned>(StateCondition::Pressed)},
         {"captured", std::string{"captured"}, static_cast<unsigned>(StateCondition::Captured)},
         {"disabled", std::string{"disabled"}, static_cast<unsigned>(StateCondition::Disabled)},
         {"focused", std::string{"focused"}, static_cast<unsigned>(StateCondition::Focused)},
         {"focusVisible", std::string{"focusVisible"},
          static_cast<unsigned>(StateCondition::FocusVisible)},
         {"dragging", std::string{"dragging"}, static_cast<unsigned>(StateCondition::Dragging)},
         {"selected", std::string{"selected"}, static_cast<unsigned>(StateCondition::Selected)}});
    RegisterEnum(builder, 21, "StateScope", {{"target", std::string{"target"}, 0}});
    RegisterEnum(
        builder, 22, "Easing",
        {{"linear", std::string{"linear"}, static_cast<unsigned>(animation::Easing::Linear)},
         {"easeInCubic", std::string{"easeInCubic"},
          static_cast<unsigned>(animation::Easing::EaseInCubic)},
         {"easeOutCubic", std::string{"easeOutCubic"},
          static_cast<unsigned>(animation::Easing::EaseOutCubic)},
         {"easeInOutCubic", std::string{"easeInOutCubic"},
          static_cast<unsigned>(animation::Easing::EaseInOutCubic)}});
    for (const auto strategy :
         {ExtensionStrategy::State, ExtensionStrategy::Transition, ExtensionStrategy::Gesture}) {
        auto descriptor = NativeExtensionDescriptor(strategy);
        builder.AddExtension(std::move(descriptor));
    }
}
} // namespace prism::runtime
