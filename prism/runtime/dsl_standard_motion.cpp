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

DomainFieldDescriptor Text(std::string name, Role role, std::size_t limit = 64)
{
    DomainFieldDescriptor field;
    field.name = std::move(name);
    field.role = role;
    field.required = true;
    field.contract.type = DslValueType::String;
    field.contract.stored_type = StoredValueType::String;
    field.contract.sources = SourceBit(ValueSource::Literal);
    field.contract.string_limit = limit;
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

DomainFieldDescriptor Bool(std::string name, Role role)
{
    DomainFieldDescriptor field;
    field.name = std::move(name);
    field.role = role;
    field.required = true;
    field.contract.type = DslValueType::Boolean;
    field.contract.stored_type = StoredValueType::Boolean;
    field.contract.sources = SourceBit(ValueSource::Literal);
    return field;
}

DomainFieldDescriptor Optional(DomainFieldDescriptor field)
{
    field.required = false;
    return field;
}

DomainDescriptor Pose(unsigned symbol, std::string name, Strategy strategy)
{
    return {{module, {symbol}},
            std::move(name),
            strategy,
            false,
            {Number("translateX", Role::TranslateX, -512, 512),
             Number("translateY", Role::TranslateY, -512, 512),
             Number("scale", Role::Scale, 0.5, 1.5), Number("originX", Role::OriginX, 0, 1),
             Number("originY", Role::OriginY, 0, 1), Number("opacity", Role::Opacity, 0, 1)},
            {},
            0,
            {}};
}

std::array<DomainDescriptor, 8> Descriptors()
{
    return {
        {{{module, {1}},
          "MotionSet",
          Strategy::MotionSet,
          true,
          {Text("id", Role::Id), Optional(Text("extends", Role::Extends)),
           Optional(Bool("reducedMotion", Role::ReducedMotion)),
           Optional(Number("highlightPhaseSpeed", Role::HighlightPhaseSpeed, 0, 12))},
          {Strategy::MotionTiming, Strategy::MotionSpring, Strategy::MotionTransition,
           Strategy::MotionChoreography},
          256,
          {Role::Id}},
         {{module, {2}},
          "Timing",
          Strategy::MotionTiming,
          false,
          {Text("name", Role::Name), Number("durationMs", Role::DurationMs, 0, 10000),
           Text("easing", Role::Easing, 128), Optional(Number("delayMs", Role::DelayMs, 0, 5000))},
          {},
          0,
          {Role::Name}},
         {{module, {3}},
          "Spring",
          Strategy::MotionSpring,
          false,
          {Text("name", Role::Name), Number("responseMs", Role::ResponseMs, 10, 5000),
           Number("dampingRatio", Role::DampingRatio, 0.1, 10.0),
           Optional(Number("delayMs", Role::DelayMs, 0, 5000)),
           Optional(Number("maxDurationMs", Role::MaxDurationMs, 50, 15000))},
          {},
          0,
          {Role::Name}},
         {{module, {4}},
          "Transition",
          Strategy::MotionTransition,
          false,
          {Text("name", Role::Name), Text("timing", Role::Timing)},
          {},
          0,
          {Role::Name}},
         {{module, {5}},
          "Choreography",
          Strategy::MotionChoreography,
          false,
          {Text("name", Role::Name)},
          {Strategy::MotionEnterPose, Strategy::MotionBackgroundPose, Strategy::MotionProjection},
          3,
          {Role::Name}},
         Pose(6, "EnterPose", Strategy::MotionEnterPose),
         Pose(7, "BackgroundPose", Strategy::MotionBackgroundPose),
         {{module, {8}},
          "Projection",
          Strategy::MotionProjection,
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
    for (const auto &descriptor : Descriptors()) {
        builder.AddDomain(descriptor);
    }
}
} // namespace prism::runtime
