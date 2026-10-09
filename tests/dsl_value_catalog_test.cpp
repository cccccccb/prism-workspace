#include "fixtures/dsl_module_fixture.hpp"
#include "prism/runtime/dsl_typed_module.hpp"
#include <algorithm>
#include <utility>

using namespace module_test;

namespace {
ValueTypeDescriptor Enumeration(double second = 2)
{
    ValueTypeDescriptor value;
    value.key = {{"Example"}, {1}};
    value.name = "Priority";
    value.contract.min_value = 0;
    value.contract.max_value = 10;
    value.members = {{"low", 1.0}, {"high", second}};
    return value;
}

CatalogBuilder Builder()
{
    CatalogBuilder builder;
    builder.AddModule({{"Example"}, {}});
    return builder;
}

template <typename F> void RejectCatalog(F operation, CatalogErrorCode code)
{
    try {
        operation();
    } catch (const CatalogError &error) {
        assert(error.Code() == code);
        return;
    }
    assert(false);
}

void CheckRegistration()
{
    auto builder = Builder();
    const auto enumeration = Enumeration();
    builder.AddValueType(enumeration);
    const auto frozen = builder.Freeze();
    assert(frozen->FindValueType(enumeration.key)->name == "Priority");
    assert(frozen->FindValueType(ModuleId{"Example"}, "Priority")->key == enumeration.key);
    assert(frozen->FindValueType(frozen->Identity(enumeration.key))->members.size() == 2);
    assert(!frozen->FindValueType(ValueTypeId{0}) && !frozen->FindValueType(ValueTypeId{9}));
    assert(!frozen->FindValueType(ModuleId{"Example"}, "Missing"));
    builder.AddValueType(enumeration);
    RejectCatalog([&] { builder.Freeze(); }, CatalogErrorCode::Duplicate);
    assert(frozen->ValueTypes().size() == 1);

    auto altered = enumeration;
    altered.key.symbol.value = 2;
    builder = Builder();
    builder.AddValueType(enumeration);
    builder.AddValueType(altered);
    RejectCatalog([&] { builder.Freeze(); }, CatalogErrorCode::Duplicate);
    altered = enumeration;
    altered.key.module.value = "Missing";
    builder = Builder();
    builder.AddValueType(altered);
    RejectCatalog([&] { builder.Freeze(); }, CatalogErrorCode::MissingReference);
    altered = enumeration;
    altered.members.back().name = "low";
    builder = Builder();
    builder.AddValueType(altered);
    RejectCatalog([&] { builder.Freeze(); }, CatalogErrorCode::Duplicate);
    for (unsigned i = 0; i < 6; ++i) {
        altered = enumeration;
        if (i == 0) {
            altered.name = "Invalid.Type";
        }
        if (i == 1) {
            altered.members.back().value = 11.0;
        }
        if (i == 2) {
            altered.contract.default_value = 3.0;
        }
        if (i == 3) {
            altered.role = ValueTypeRole::Nodes;
        }
        if (i == 4) {
            altered.members.back().name = "bad-name";
        }
        if (i == 5) {
            altered.contract.stored_type = StoredValueType::Boolean;
        }
        builder = Builder();
        builder.AddValueType(altered);
        RejectCatalog([&] { builder.Freeze(); }, CatalogErrorCode::InvalidDescriptor);
    }
    builder = Builder();
    builder.AddValueType(enumeration);
    builder.AddPrimitive({Kind::Box, false});
    TypeDescriptor type;
    type.key = {{"Example"}, {3}};
    type.name = "Priority";
    builder.AddType(type);
    RejectCatalog([&] { builder.Freeze(); }, CatalogErrorCode::Duplicate);
}

void CheckPropertyReference()
{
    auto builder = Builder();
    builder.AddValueType(Enumeration());
    PropertyDescriptor property;
    property.key = {{"Example"}, {1}};
    property.name = "priority";
    property.value_type = Enumeration().key;
    builder.AddProperty(property);
    assert(builder.Freeze()->FindProperty(property.key)->value_type == property.value_type);
    builder = Builder();
    builder.AddProperty(property);
    RejectCatalog([&] { builder.Freeze(); }, CatalogErrorCode::MissingReference);

    builder = Builder();
    builder.AddModule({{"User"}, {}});
    builder.AddValueType(Enumeration());
    property.key.module.value = "User";
    builder.AddProperty(property);
    RejectCatalog([&] { builder.Freeze(); }, CatalogErrorCode::MissingReference);
}

void CheckDigest()
{
    auto builder = Builder();
    auto value = Enumeration();
    builder.AddValueType(value);
    const auto digest = CatalogContentDigest(*builder.Freeze());
    std::reverse(value.members.begin(), value.members.end());
    builder = Builder();
    builder.AddValueType(value);
    assert(CatalogContentDigest(*builder.Freeze()) == digest);
    builder = Builder();
    builder.AddValueType(Enumeration(3));
    assert(CatalogContentDigest(*builder.Freeze()) != digest);
}

void CheckStandardTypes()
{
    const auto catalog = StandardDslCatalog();
    const auto *number = catalog->FindValueType(ModuleId{"Prism.Core"}, "Number");
    const auto *nodes = catalog->FindValueType(ModuleId{"Prism.Core"}, "Nodes");
    const auto *icon = catalog->FindValueType(ModuleId{"Prism.Core"}, "Icon");
    assert(number && nodes && nodes->role == ValueTypeRole::Nodes && icon);
    assert(std::any_of(icon->members.begin(), icon->members.end(), [](const auto &member) {
        return member.name == "wifiOff" && member.value == PropertyValue{std::string{"wifi-off"}};
    }));
    ModuleIndexBuilder builder(catalog);
    builder.AddProvider(std::make_shared<const MemorySourceProvider>(
        SourceProviderId{"test"},
        std::map<std::string, std::string>{
            {"main.prism", "import Prism.Core as C; import Prism.Controls as UI; export document "
                           "Main { UI.HStack(align:C.Align.center) {} }"}}));
    const ModuleEntryRequest entry{"Main", "main.prism#Main"};
    const auto graph = ResolveModules(builder.Freeze(),
                                      {{"App"}, {"test"}, "", {{"Prism.Core"}, {"Prism.Controls"}}},
                                      std::span(&entry, 1), Context());
    const auto file = graph->Entries()[0].symbol.source;
    assert(graph->Resolve(file, {"C.Number", {}}).kind == ModuleSymbolKind::ValueType);
    assert(graph->Resolve(file, {"C.Align.center", {}}).kind == ModuleSymbolKind::EnumMember);
    Reject([&] { graph->Resolve(file, {"C.Align.missing", {}}); }, ModuleErrorCode::UnknownSymbol);
    const auto lock = CreateModuleLock(*graph);
    assert(DecodeModuleLock(EncodeModuleLock(lock)) == lock);
    VerifyModuleLock(lock, *graph);
    assert(BindModule(graph)->Catalog() == catalog);
}
} // namespace

int main()
{
    CheckRegistration();
    CheckPropertyReference();
    CheckDigest();
    CheckStandardTypes();
}
