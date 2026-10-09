#include "dsl_native_domains_p.hpp"
#include "prism/contracts/motion.hpp"
#include "prism/runtime/dsl_catalog.hpp"
#include <array>
#include <utility>

namespace prism::runtime {
namespace {
using Role = DomainFieldRole;
using Strategy = DomainStrategy;
const ModuleId module{"Prism.Motion"};

DomainFieldDescriptor Text(std::string name, Role role)
{
    DomainFieldDescriptor field;
    field.name = std::move(name);
    field.role = role;
    field.required = true;
    field.contract.type = DslValueType::String;
    field.contract.stored_type = StoredValueType::String;
    field.contract.sources = SourceBit(ValueSource::Literal);
    field.contract.string_limit = 64;
    field.contract.allow_empty = false;
    return field;
}

DomainFieldDescriptor Number(std::string name, Role role, double minimum, double maximum)
{
    DomainFieldDescriptor field;
    field.name = std::move(name);
    field.role = role;
    field.required = true;
    field.contract.sources = SourceBit(ValueSource::Literal);
    field.contract.min_value = minimum;
    field.contract.max_value = maximum;
    return field;
}

DomainDescriptor Pose(unsigned symbol, std::string name, Strategy strategy, double opacity_max)
{
    return {{module, {symbol}},
            std::move(name),
            strategy,
            false,
            {Number("translateX", Role::TranslateX, -512, 512),
             Number("translateY", Role::TranslateY, -512, 512),
             Number("scale", Role::Scale, 0.5, 1.5), Number("originX", Role::OriginX, 0, 1),
             Number("originY", Role::OriginY, 0, 1),
             Number("opacity", Role::Opacity, 0, opacity_max)},
            {},
            0,
            {}};
}

std::array<DomainDescriptor, 7> Descriptors()
{
    auto easing = Text("easing", Role::Easing);
    easing.value_type = ValueTypeKey{module, {8}};
    return {
        {{{module, {1}},
          "MotionSet",
          Strategy::MotionSet,
          true,
          {Text("id", Role::Id)},
          {Strategy::MotionTiming, Strategy::MotionTransition, Strategy::MotionTaskPresentation},
          128,
          {Role::Id}},
         {{module, {2}},
          "Timing",
          Strategy::MotionTiming,
          false,
          {Text("name", Role::Name), Number("durationMs", Role::DurationMs, 0, 10000), easing},
          {},
          0,
          {Role::Name}},
         {{module, {3}},
          "Transition",
          Strategy::MotionTransition,
          false,
          {Text("name", Role::Name), Text("timing", Role::Timing)},
          {},
          0,
          {Role::Name}},
         {{module, {4}},
          "TaskPresentation",
          Strategy::MotionTaskPresentation,
          false,
          {},
          {Strategy::MotionPanelHidden, Strategy::MotionOwnerOpen, Strategy::MotionPanelProjection},
          3,
          {}},
         Pose(5, "PanelHidden", Strategy::MotionPanelHidden, 0),
         Pose(6, "OwnerOpen", Strategy::MotionOwnerOpen, 1),
         {{module, {7}},
          "PanelProjection",
          Strategy::MotionPanelProjection,
          false,
          {Number("rotateX", Role::RotateX, -45, 45),
           Number("distance", Role::Distance, 256, 8192)},
          {},
          0,
          {}}}};
}
} // namespace

const DomainDescriptor &NativeMotionDomainDescriptor(DomainStrategy strategy)
{
    static const auto descriptors = Descriptors();
    const auto index = static_cast<unsigned>(strategy) - static_cast<unsigned>(Strategy::MotionSet);
    if (index >= descriptors.size()) {
        throw CatalogError(CatalogErrorCode::InvalidDescriptor, "Unknown domain strategy");
    }
    return descriptors[index];
}

void RegisterStandardMotionDomains(CatalogBuilder &builder)
{
    builder.AddModule({module, {{"Prism.Core"}}});
    ValueTypeDescriptor easing;
    easing.key = {module, {8}};
    easing.name = "Easing";
    easing.contract = Text("", Role::Easing).contract;
    using Easing = contracts::MotionEasing;
    easing.members = {
        {"Linear", std::string("linear"), static_cast<unsigned>(Easing::Linear)},
        {"EaseInCubic", std::string("easeInCubic"), static_cast<unsigned>(Easing::EaseInCubic)},
        {"EaseOutCubic", std::string("easeOutCubic"), static_cast<unsigned>(Easing::EaseOutCubic)},
        {"EaseInOutCubic", std::string("easeInOutCubic"),
         static_cast<unsigned>(Easing::EaseInOutCubic)}};
    builder.AddValueType(std::move(easing));
    for (const auto &descriptor : Descriptors()) {
        builder.AddDomain(descriptor);
    }
}
} // namespace prism::runtime
