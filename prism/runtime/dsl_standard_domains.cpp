#include "dsl_native_domains_p.hpp"
#include "prism/runtime/dsl_catalog.hpp"
#include <array>
#include <limits>
#include <stdexcept>
#include <utility>

namespace prism::runtime {
namespace {
ValueContract Scalar(StoredValueType storage)
{
    ValueContract value;
    value.sources = SourceBit(ValueSource::Literal);
    value.stored_type = storage;
    switch (storage) {
    case StoredValueType::Number:
        value.type = DslValueType::Number;
        value.min_value = -std::numeric_limits<double>::max();
        value.max_value = std::numeric_limits<double>::max();
        break;
    case StoredValueType::Color:
        value.type = DslValueType::Color;
        break;
    case StoredValueType::Boolean:
        value.type = DslValueType::Boolean;
        break;
    default:
        value.type = DslValueType::String;
        value.string_limit = 1024 * 1024;
        break;
    }
    return value;
}

DomainFieldDescriptor Text(std::string name, DomainFieldRole role, std::size_t limit)
{
    DomainFieldDescriptor field;
    field.name = std::move(name);
    field.role = role;
    field.contract = Scalar(StoredValueType::String);
    field.contract.string_limit = limit;
    field.contract.allow_empty = false;
    field.required = true;
    return field;
}

std::array<DomainDescriptor, 3> Descriptors()
{
    using Role = DomainFieldRole;
    const ModuleId module{"Prism.Loading"};
    DomainDescriptor root{{module, {1}},
                          "Interface",
                          DomainStrategy::LoadInterface,
                          true,
                          {Text("layout", Role::Layout, 4096)},
                          {DomainStrategy::LoadBinding, DomainStrategy::LoadComponent},
                          8191,
                          {}};
    auto type = Text("type", Role::BindingType, 128);
    type.value_type = ValueTypeKey{module, {4}};
    auto initial = Text("initial", Role::Initial, 1024 * 1024);
    initial.selector = Role::BindingType;
    for (const auto storage : {StoredValueType::Number, StoredValueType::Color,
                               StoredValueType::Boolean, StoredValueType::String}) {
        initial.cases.push_back({static_cast<unsigned>(storage), Scalar(storage), {}});
    }
    DomainDescriptor binding{{module, {2}},
                             "Binding",
                             DomainStrategy::LoadBinding,
                             false,
                             {Text("name", Role::Name, 128), type, initial},
                             {},
                             0,
                             {}};
    auto phase = Text("phase", Role::Phase, 128);
    phase.value_type = ValueTypeKey{module, {5}};
    auto after = Text("after", Role::After, 128);
    after.required = false;
    after.list = true;
    after.max_items = 128;
    DomainDescriptor unit{
        {module, {3}},
        "Component",
        DomainStrategy::LoadComponent,
        false,
        {Text("id", Role::Id, 128), Text("source", Role::Source, 4096), phase, after},
        {},
        0,
        {}};
    return {root, binding, unit};
}

ValueTypeDescriptor Enumeration(unsigned symbol, std::string name,
                                std::vector<EnumMemberDescriptor> members)
{
    ValueTypeDescriptor type;
    type.key = {{"Prism.Loading"}, {symbol}};
    type.name = std::move(name);
    type.contract = Scalar(StoredValueType::String);
    type.contract.string_limit = 128;
    type.contract.allow_empty = false;
    type.members = std::move(members);
    return type;
}
} // namespace

const DomainDescriptor &NativeDomainDescriptor(DomainStrategy strategy)
{
    static const auto descriptors = Descriptors();
    const auto index = static_cast<unsigned>(strategy);
    if (index >= static_cast<unsigned>(DomainStrategy::MotionSet)) {
        return NativeMotionDomainDescriptor(strategy);
    }
    if (index >= descriptors.size()) {
        return NativeThemeDomainDescriptor(strategy);
    }
    return descriptors[index];
}

std::span<const unsigned> NativeDomainCodes(DomainFieldRole role)
{
    static const std::array<unsigned, 4> binding{0, 1, 2, 3};
    static const std::array<unsigned, 2> phase{0, 1};
    static const std::array<unsigned, 3> state{0, 1, 2};
    static const std::array<unsigned, 1> shape{0};
    if (role == DomainFieldRole::BindingType || role == DomainFieldRole::Easing) {
        return binding;
    }
    if (role == DomainFieldRole::Phase || role == DomainFieldRole::Polarity ||
        role == DomainFieldRole::Contrast || role == DomainFieldRole::InputShape ||
        role == DomainFieldRole::ShadowStyle) {
        return phase;
    }
    if (role == DomainFieldRole::State) {
        return state;
    }
    if (role == DomainFieldRole::Shape) {
        return shape;
    }
    return {};
}

void RegisterStandardDomains(CatalogBuilder &builder)
{
    builder.AddModule({{"Prism.Loading"}, {{"Prism.Core"}}});
    builder.AddValueType(Enumeration(
        4, "BindingType",
        {{"Number", std::string("number"), static_cast<unsigned>(StoredValueType::Number)},
         {"Color", std::string("color"), static_cast<unsigned>(StoredValueType::Color)},
         {"Boolean", std::string("bool"), static_cast<unsigned>(StoredValueType::Boolean)},
         {"String", std::string("string"), static_cast<unsigned>(StoredValueType::String)}}));
    builder.AddValueType(Enumeration(
        5, "Phase",
        {{"Critical", std::string("critical"), 0}, {"Deferred", std::string("deferred"), 1}}));
    for (const auto &descriptor : Descriptors()) {
        builder.AddDomain(descriptor);
    }
    RegisterStandardThemeDomains(builder);
    RegisterStandardMotionDomains(builder);
}
} // namespace prism::runtime
