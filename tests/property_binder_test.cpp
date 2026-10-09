#include "prism/runtime/dsl_frontend.hpp"
#include "prism/runtime/dsl_module.hpp"
#include "prism/runtime/node_property_contract.hpp"
#include "prism/runtime/property_binder.hpp"
#include <cassert>
#include <limits>

using namespace prism::runtime;

namespace {
const ModuleId module{"Test.Bindings"};

TypeDescriptor Type(unsigned id, std::string name)
{
    TypeDescriptor type;
    type.key = {module, StableSymbolId{id}};
    type.name = std::move(name);
    return type;
}

CatalogBuilder Builder()
{
    CatalogBuilder builder;
    RegisterStandardDsl(builder);
    builder.AddModule({module, {ModuleId{"Prism.Core"}}});
    return builder;
}

template <typename F> void SemanticFailure(F operation, std::string_view expected)
{
    try {
        operation();
        assert(false);
    } catch (const LoadFailure &failure) {
        assert(failure.Diagnostic().stage == LoadStage::Semantic);
        assert(failure.Diagnostic().message.find(expected) != std::string::npos);
    }
}

template <typename F> void DescriptorFailure(F operation)
{
    try {
        operation();
        assert(false);
    } catch (const CatalogError &error) {
        assert(error.Code() == CatalogErrorCode::InvalidDescriptor);
    }
}

void ReferencesAndSources()
{
    auto catalog = StandardDslCatalog();
    const auto text = catalog->Identity(catalog->FindType("Text")->key);
    PropertyBinder binder(catalog, {"test", "ui/Main.prism", {}});
    const auto positional = binder.Positional(text, 0);
    const auto named = binder.Resolve(text, "text");
    assert(positional.key == named.key && positional.property == named.property);
    assert(positional.native_slot == DslProperty::Text);
    PropertyWriteSet writes;
    assert(writes.Insert(positional));
    assert(!writes.Insert(named));
    const auto model = binder.Bind(named, SyntaxValue{BindingValue{"title"}});
    assert(std::get<BoundModelValue>(model.value).type == StoredValueType::String);
    const auto font = binder.Resolve(text, "font");
    SemanticFailure([&] { binder.Bind(font, SyntaxValue{BindingValue{"title"}}); },
                    "inconsistent model");
    SemanticFailure([&] { binder.Literal(font, 0.0); }, "invalid numeric");
    SemanticFailure([&] { binder.Literal(font, std::string("big")); }, "wrong value type");
    SemanticFailure([&] { binder.Literal(font, std::numeric_limits<double>::infinity()); },
                    "invalid numeric");
    assert(
        std::get<BoundThemeValue>(binder.Bind(font, SyntaxValue{std::string("@font.body")}).value)
            .name == "font.body");
    SemanticFailure([&] { binder.Bind(named, SyntaxValue{std::string("@font.body")}); },
                    "theme references");
    const auto slider = catalog->Identity(catalog->FindType("Slider")->key);
    const auto minimum = binder.Resolve(slider, "minimum");
    SemanticFailure([&] { binder.Bind(minimum, SyntaxValue{BindingValue{"domain"}}); },
                    "binding source");
    SemanticFailure([&] { binder.Bind(minimum, SyntaxValue{std::string("@font.body")}); },
                    "theme references");
    auto forged = font;
    forged.key = named.key;
    try {
        binder.Descriptor(forged);
        assert(false);
    } catch (const std::invalid_argument &) {
    }
}

void UnlimitedAndRequired()
{
    auto builder = Builder();
    auto type = Type(1, "Many");
    for (unsigned index = 1; index <= 130; ++index) {
        PropertyDescriptor property;
        property.key = {module, StableSymbolId{index}};
        property.name = "item" + std::to_string(index);
        type.properties.push_back(property.key);
        builder.AddProperty(property);
    }
    type.required_properties = {type.properties.back()};
    builder.AddType(type);
    const auto catalog = builder.Freeze();
    const auto owner = catalog->Identity(type.key);
    PropertyBinder binder(catalog, {});
    PropertyWriteSet written;
    SemanticFailure([&] { binder.CheckRequired(owner, written); }, "requires item130");
    for (const auto &key : type.properties) {
        const auto ref = binder.Resolve(owner, key);
        assert(written.Insert(ref));
        assert(!written.Insert(ref));
        assert(std::get<double>(std::get<PropertyValue>(binder.Literal(ref, 3.0).value)) == 3);
    }
    binder.CheckRequired(owner, written);
}

void DefaultsAndCanonicalDuplicates()
{
    auto builder = Builder();
    auto type = Type(1, "Panel");
    type.properties = {NativePropertyKey(DslProperty::Width), NativePropertyKey(DslProperty::Clip)};
    type.positional = {type.properties[0]};
    type.required_properties = {type.properties[0]};
    type.bounds = {{type.properties[0], 10, 30}};
    builder.AddType(type);
    const auto catalog = builder.Freeze();
    SemanticFailure([&] { PrepareComponent("Panel", {}, catalog); }, "requires width");
    SemanticFailure([&] { PrepareComponent("Panel(31)", {}, catalog); }, "invalid numeric");
    SemanticFailure([&] { PrepareComponent("Panel(20,width:20)", {}, catalog); },
                    "duplicate property");
    SemanticFailure([&] { PrepareComponent("Panel(20).width(25)", {}, catalog); },
                    "duplicate property");
    SemanticFailure([&] { PrepareComponent("Panel(20,clip:false).clip()", {}, catalog); },
                    "duplicate property");
    const auto prepared = PrepareComponent("Panel(20).clip()", {}, catalog);
    assert(prepared.Root().properties.size() == 2);
    assert(std::get<bool>(prepared.Root().properties.back().value));
    const auto spacing = PrepareComponent("HStack(spacing:12)");
    assert(spacing.Root().properties.size() == 1);
    assert(std::get<double>(spacing.Root().properties.front().value) == 12);
    try {
        PrepareComponent("Panel(\n width:31\n)", {"panel", "ui/Panel.prism", {}}, catalog);
        assert(false);
    } catch (const LoadFailure &failure) {
        assert(failure.Diagnostic().span);
        assert(failure.Diagnostic().span->begin.line == 2);
        assert(failure.Diagnostic().source.source_path == "ui/Panel.prism");
    }
}

CatalogLease CustomContract(unsigned variation)
{
    CatalogBuilder builder;
    const auto standard = StandardDslCatalog();
    for (const auto &item : standard->Modules()) {
        builder.AddModule(item);
    }
    for (const auto &item : standard->Domains()) {
        builder.AddDomain(item);
    }
    for (const auto &item : standard->Geometries()) {
        builder.AddGeometry(item);
    }
    for (const auto &item : standard->Extensions()) {
        builder.AddExtension(item);
    }
    for (const auto &item : standard->ValueTypes()) {
        builder.AddValueType(item);
    }
    for (const auto &item : standard->Primitives()) {
        builder.AddPrimitive(item);
    }
    for (auto item : standard->Properties()) {
        if (item.target == DslProperty::Width) {
            item.default_value = variation == 1 ? 14.0 : 12.0;
            if (variation == 2) {
                item.sources = SourceBit(ValueSource::Literal);
            }
        }
        if (item.target == DslProperty::Clip && variation == 3) {
            item.modifier_default = false;
        }
        builder.AddProperty(std::move(item));
    }
    builder.AddModule({module, {ModuleId{"Prism.Core"}}});
    auto type = Type(1, "Panel");
    type.properties = {NativePropertyKey(DslProperty::Width), NativePropertyKey(DslProperty::Clip)};
    if (variation != 4) {
        type.required_properties = {type.properties[0]};
    }
    type.bounds = {{type.properties[0], 10, variation == 5 ? 40.0 : 30.0}};
    builder.AddType(type);
    return builder.Freeze();
}

void CatalogContractsAndDigest()
{
    const auto catalog = CustomContract(0);
    const auto baseline = CatalogContentDigest(*catalog);
    for (unsigned change = 1; change <= 5; ++change) {
        assert(CatalogContentDigest(*CustomContract(change)) != baseline);
    }
    const auto defaults = PrepareComponent("Panel().clip()", {}, catalog);
    assert(defaults.Root().properties.size() == 2);
    const auto modified = PrepareComponent("Panel().clip()", {}, CustomContract(3));
    assert(!std::get<bool>(modified.Root().properties.front().value));
    auto builder = Builder();
    auto base = Type(1, "Base");
    base.properties = {NativePropertyKey(DslProperty::Width)};
    base.bounds = {{base.properties[0], 10, 30}};
    base.required_properties = base.properties;
    builder.AddType(base);
    auto child = Type(2, "Child");
    child.base = base.key;
    child.bounds = {{base.properties[0], 12, 25}};
    builder.AddType(child);
    const auto inherited = builder.Freeze();
    assert(inherited->FindType(child.key)->required_properties == base.required_properties);
    SemanticFailure([&] { PrepareComponent("Child(width:26)", {}, inherited); }, "invalid numeric");
    child.key.symbol.value = 3;
    child.name = "Widened";
    child.bounds.front().maximum = 40;
    builder.AddType(child);
    DescriptorFailure([&] { builder.Freeze(); });
    auto invalid = Builder();
    auto property = *StandardDslCatalog()->FindProperty(DslProperty::Width);
    property.key = {module, StableSymbolId{1}};
    property.target = DslProperty::Clip;
    property.name = "wrongSlot";
    invalid.AddProperty(property);
    DescriptorFailure([&] { invalid.Freeze(); });
}

void NativeCapabilityBoundaries()
{
    for (unsigned variation = 0; variation < 3; ++variation) {
        auto builder = Builder();
        auto property = *StandardDslCatalog()->FindProperty(DslProperty::Width);
        if (variation == 0) {
            property.transition_kinds = {Kind::Visual};
        } else if (variation == 1) {
            property.state_kinds = {Kind::Visual};
        } else {
            property.affects = Dirty::Paint;
        }
        builder.AddProperty(property);
        DescriptorFailure([&] { builder.Freeze(); });
    }
    auto builder = Builder();
    auto minimum = *StandardDslCatalog()->FindProperty(DslProperty::Minimum);
    minimum.sources |= SourceBit(ValueSource::Model);
    builder.AddProperty(minimum);
    DescriptorFailure([&] { builder.Freeze(); });
}

} // namespace

int main()
{
    ReferencesAndSources();
    UnlimitedAndRequired();
    DefaultsAndCanonicalDuplicates();
    CatalogContractsAndDigest();
    NativeCapabilityBoundaries();
}
