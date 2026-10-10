#include "prism/runtime/dsl_catalog.hpp"
#include "prism/runtime/dsl_schema.hpp"
#include "prism/runtime/dsl_syntax.hpp"
#include "prism/runtime/prepared_component.hpp"
#include <cassert>
#include <cmath>
#include <limits>
#include <thread>
#include <type_traits>

using namespace prism::runtime;

namespace {
const ModuleId test_module{"Test.Controls"};

PropertyDescriptor Property(unsigned symbol, std::string name)
{
    PropertyDescriptor result;
    result.key = {test_module, StableSymbolId{symbol}};
    result.name = std::move(name);
    return result;
}

TypeDescriptor Type(unsigned symbol, std::string name)
{
    TypeDescriptor result;
    result.key = {test_module, StableSymbolId{symbol}};
    result.name = std::move(name);
    return result;
}

CatalogBuilder Builder()
{
    CatalogBuilder result;
    result.AddModule({test_module, {}});
    result.AddPrimitive({Kind::Box, true});
    return result;
}

void Reject(const CatalogBuilder &builder, CatalogErrorCode code)
{
    try {
        builder.Freeze();
        assert(false);
    } catch (const CatalogError &error) {
        assert(error.Code() == code);
    }
}

void CheckOwnedUnlimitedProperties()
{
    auto builder = Builder();
    auto type = Type(1, "ManyProperties");
    for (unsigned i = 1; i <= 130; ++i) {
        auto property = Property(i, "property" + std::to_string(i));
        property.default_value = 4.0;
        type.properties.push_back(property.key);
        builder.AddProperty(property);
        property.name = "MutatedByCaller";
    }
    type.positional = {type.properties.back()};
    builder.AddType(type);
    const auto frozen = builder.Freeze();
    const auto type_id = frozen->Identity(type.key);
    for (const auto &key : type.properties) {
        const auto id = frozen->Identity(key);
        assert(id && frozen->Allows(type_id, id));
        assert(frozen->FindProperty(id)->name != "MutatedByCaller");
        assert(frozen->FindProperty(id)->default_value == PropertyValue{4.0});
    }
    assert(frozen->FindProperty(type_id, "property130"));
    assert(frozen->Identity(type.properties.back()).value > 64);
    assert(!frozen->FindType(type.key)->allowed_properties);
    assert(!frozen->FindProperty(PropertyId{}));
    assert(!frozen->FindType(TypeId{999}));
    assert(!frozen->Allows(type_id, PropertyId{999}));

    builder.AddProperty(Property(131, "next"));
    const auto updated = builder.Freeze();
    assert(updated->Properties().size() == 131);
    assert(frozen->Properties().size() == 130);
    assert(!frozen->FindProperty("next"));
}

void CheckConflictsAndReferences()
{
    auto duplicate = Builder();
    duplicate.AddModule({test_module, {}});
    Reject(duplicate, CatalogErrorCode::Duplicate);

    duplicate = Builder();
    duplicate.AddPrimitive({Kind::Box, true});
    Reject(duplicate, CatalogErrorCode::Duplicate);

    duplicate = Builder();
    duplicate.AddProperty(Property(1, "first"));
    duplicate.AddProperty(Property(1, "second"));
    Reject(duplicate, CatalogErrorCode::Duplicate);

    duplicate = Builder();
    duplicate.AddProperty(Property(1, "same"));
    duplicate.AddProperty(Property(2, "same"));
    Reject(duplicate, CatalogErrorCode::Duplicate);

    duplicate = Builder();
    duplicate.AddType(Type(1, "first"));
    duplicate.AddType(Type(1, "second"));
    Reject(duplicate, CatalogErrorCode::Duplicate);
    duplicate = Builder();
    duplicate.AddType(Type(1, "same"));
    duplicate.AddType(Type(2, "same"));
    Reject(duplicate, CatalogErrorCode::Duplicate);

    auto missing = Builder();
    auto type = Type(1, "Dangling");
    type.properties = {Property(1, "missing").key};
    missing.AddType(type);
    Reject(missing, CatalogErrorCode::MissingReference);
    missing = Builder();
    type.properties.clear();
    type.base = Type(2, "missing").key;
    missing.AddType(type);
    Reject(missing, CatalogErrorCode::MissingReference);

    missing = Builder();
    type.base.reset();
    type.positional = {Property(1, "missing").key};
    missing.AddType(type);
    Reject(missing, CatalogErrorCode::MissingReference);

    missing = Builder();
    auto property = Property(1, "foreign");
    property.key.module = ModuleId{"Other.Controls"};
    missing.AddProperty(property);
    Reject(missing, CatalogErrorCode::MissingReference);
}

void CheckInvalidDescriptors()
{
    auto builder = Builder();
    auto property = Property(1, "wrongType");
    property.stored_type = StoredValueType::Boolean;
    builder.AddProperty(property);
    Reject(builder, CatalogErrorCode::InvalidDescriptor);

    builder = Builder();
    property = Property(1, "badRange");
    property.min_value = 20;
    property.max_value = 1;
    builder.AddProperty(property);
    Reject(builder, CatalogErrorCode::InvalidDescriptor);

    builder = Builder();
    property = Property(1, "badDefault");
    property.default_value = -1.0;
    builder.AddProperty(property);
    Reject(builder, CatalogErrorCode::InvalidDescriptor);

    builder = Builder();
    property = Property(1, "badAnimation");
    property.type = DslValueType::String;
    property.stored_type = StoredValueType::String;
    property.transition_kinds = {Kind::Box};
    builder.AddProperty(property);
    Reject(builder, CatalogErrorCode::InvalidDescriptor);

    builder = Builder();
    property = Property(1, "missingPrimitive");
    property.transition_kinds = {Kind::Text};
    builder.AddProperty(property);
    Reject(builder, CatalogErrorCode::MissingReference);

    builder = Builder();
    auto type = Type(1, "badDefaults");
    type.default_spacing = 8;
    builder.AddType(type);
    Reject(builder, CatalogErrorCode::InvalidDescriptor);

    builder = Builder();
    property = Property(1, "duplicateEnum");
    property.type = DslValueType::String;
    property.stored_type = StoredValueType::String;
    property.accepted_strings = {"x", "x"};
    builder.AddProperty(property);
    Reject(builder, CatalogErrorCode::Duplicate);
}

void CheckCyclesAndInheritance()
{
    CatalogBuilder modules;
    modules.AddModule({ModuleId{"A"}, {ModuleId{"B"}}});
    modules.AddModule({ModuleId{"B"}, {ModuleId{"A"}}});
    Reject(modules, CatalogErrorCode::Cycle);

    auto builder = Builder();
    auto base = Type(1, "Base");
    auto derived = Type(2, "Derived");
    base.base = derived.key;
    derived.base = base.key;
    builder.AddType(base);
    builder.AddType(derived);
    Reject(builder, CatalogErrorCode::Cycle);

    builder = Builder();
    base.base.reset();
    derived.base.reset();
    base.dependencies = {derived.key};
    derived.dependencies = {base.key};
    builder.AddType(base);
    builder.AddType(derived);
    Reject(builder, CatalogErrorCode::Cycle);

    builder = Builder();
    base.dependencies.clear();
    derived.dependencies.clear();
    derived.base = base.key;
    auto property = Property(1, "inherited");
    base.properties = {property.key};
    derived.positional = {property.key};
    builder.AddProperty(property);
    builder.AddType(derived); // Forward reference, resolved in dependency order.
    builder.AddType(base);
    const auto catalog = builder.Freeze();
    assert(catalog->Allows(catalog->Identity(derived.key), catalog->Identity(property.key)));
}

void ReadSnapshot(CatalogLease catalog)
{
    for (int i = 0; i < 1000; ++i) {
        const auto *text = catalog->FindType("Text");
        assert(text && text->kind == Kind::Text);
        assert(catalog->FindProperty(catalog->Identity(text->key), "text"));
    }
}

void CheckStandardAndExtension()
{
    const auto standard = StandardDslCatalog();
    for (unsigned i = 0; i <= static_cast<unsigned>(DslProperty::Last); ++i) {
        const auto slot = static_cast<DslProperty>(i);
        assert(standard->FindProperty(slot) == FindProperty(slot));
        assert(standard->FindProperty(NativePropertyKey(slot))->target == slot);
    }
    assert(standard->Types().size() == 29);
    const auto *mount = standard->FindType("Slot");
    assert(mount && mount->lowering == TypeLowering::Slot && mount->slot_component);
    assert(!standard->FindProperty(*mount->slot_component)->target);
    assert(FindComponent("Button") == standard->FindType("Button"));
    assert(FindComponent("Button")->positional.size() == 2);
    assert(FindComponent("HStack")->default_spacing == 8);
    assert(SupportsContour(Kind::Box) && !SupportsContour(Kind::Icon));
    assert(SupportsState(Kind::Visual, DslProperty::OriginX));
    assert(!SupportsTransition(Kind::Visual, DslProperty::OriginX));
    assert(!SupportsState(Kind::Progress, DslProperty::Value));
    assert(ValidPropertyValue(DslProperty::Font, 14.0));
    assert(!ValidPropertyValue(DslProperty::Font, 0.0));
    assert(!ValidPropertyValue(DslProperty::Width, std::numeric_limits<double>::quiet_NaN()));
    assert(!ValidPropertyValue(DslProperty::Align, std::string("bad")));
    assert(!ValidPropertyValue(DslProperty::TooltipFor, std::string("")));
    assert(!ValidPropertyValue(DslProperty::TooltipFor, std::string("a\0b", 3)));

    CatalogBuilder builder;
    RegisterStandardDsl(builder);
    builder.AddModule({test_module, {ModuleId{"Prism.Core"}, ModuleId{"Prism.Controls"}}});
    auto custom = Type(1, "LaunchTile");
    const auto *button = standard->FindType("Button");
    custom.kind = button->kind;
    custom.base = button->key;
    custom.positional = button->positional;
    custom.label_type = button->label_type;
    builder.AddType(custom);
    // A private same-spelled property must not make the standard Text ambiguous in its own type.
    builder.AddProperty(Property(2, "text"));
    auto catalog = builder.Freeze();
    assert(!catalog->FindProperty("text"));
    assert(catalog->FindProperty(ModuleId{"Prism.Core"}, "text"));
    assert(ParseSyntax("LaunchTile(\"Run\", \"launch\")").name == "LaunchTile");
    auto prepared = PrepareComponent("LaunchTile(\"Run\", \"launch\")", {}, catalog);
    auto linked = LinkComponent(prepared);
    assert(linked.kind == Kind::Box && linked.children.front().kind == Kind::Text);
    assert(linked.properties.front().id == DslProperty::Action);
    assert(std::get<std::string>(linked.properties.front().value) == "launch");
    assert(PrepareComponent("Text(\"kept\")", {}, catalog).Root().kind == Kind::Text);

    std::weak_ptr<const FrozenCatalog> lifetime = catalog;
    catalog.reset();
    assert(!lifetime.expired());
    assert(prepared.Catalog()->FindType("LaunchTile"));
    std::thread first(ReadSnapshot, prepared.Catalog());
    std::thread second(ReadSnapshot, prepared.Catalog());
    first.join();
    second.join();
    prepared = PrepareComponent("Text(\"replace\")");
    assert(!lifetime.expired()); // Linked nodes retain their runtime property contracts.
    linked = {};
    assert(lifetime.expired());
}
} // namespace

int main()
{
    static_assert(!std::is_convertible_v<TypeId, PropertyId>);
    static_assert(!std::is_convertible_v<TypeKey, PropertyKey>);
    CheckOwnedUnlimitedProperties();
    CheckConflictsAndReferences();
    CheckInvalidDescriptors();
    CheckCyclesAndInheritance();
    CheckStandardAndExtension();
}
