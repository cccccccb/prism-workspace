#include "fixtures/dsl_module_fixture.hpp"
#include <nlohmann/json.hpp>
using namespace module_test;

namespace {
void CheckLock()
{
    const auto graph = Graph();
    const auto lock = CreateModuleLock(*graph);
    const auto text = EncodeModuleLock(lock);
    assert(DecodeModuleLock(text) == lock);
    assert(graph->Index()->Find({"org.example.widgets"})->resources.size() == 1);
    VerifyModuleLock(lock, *graph);
    assert(ModuleGraphDigest(*Graph()) == ModuleGraphDigest(*graph));
    auto files = Files();
    files["widgets/ui/Section.prism"] += "\n// changed dependency";
    const auto changed = Graph(Index(files));
    assert(ModuleGraphDigest(*changed) != ModuleGraphDigest(*graph));
    Reject([&] { VerifyModuleLock(lock, *changed); }, ModuleErrorCode::LockMismatch);
    files = Files();
    files["app/ui/Main.prism"] += "\n// changed entry source";
    Reject([&] { VerifyModuleLock(lock, *Graph(Index(files))); }, ModuleErrorCode::LockMismatch);
    auto edited = lock;
    edited.sources.front().content = DigestContent("tampered");
    Reject([&] { EncodeModuleLock(edited); }, ModuleErrorCode::InvalidManifest);
    edited = lock;
    edited.modules.back().resources.front().source = "changed";
    Reject([&] { EncodeModuleLock(edited); }, ModuleErrorCode::InvalidManifest);
    edited = lock;
    edited.entries.front().path = "missing";
    Reject([&] { EncodeModuleLock(edited); }, ModuleErrorCode::InvalidManifest);
    auto json = nlohmann::json::parse(text);
    json["extra"] = 1;
    Reject([&] { DecodeModuleLock(json.dump()); }, ModuleErrorCode::InvalidManifest);
    json = nlohmann::json::parse(text);
    json["modules"][0]["native"] = "yes";
    Reject([&] { DecodeModuleLock(json.dump()); }, ModuleErrorCode::InvalidManifest);
    json = nlohmann::json::parse(text);
    json["compiler"] = std::string(64, 'z');
    try {
        DecodeModuleLock(json.dump());
        assert(false);
    } catch (const SourceError &error) {
        assert(error.Code() == SourceErrorCode::InvalidEncoding);
    }
    const auto duplicate = "{\"catalog\":\"bad\"," + text.substr(1);
    Reject([&] { DecodeModuleLock(duplicate); }, ModuleErrorCode::InvalidManifest);
    json = nlohmann::json::parse(text);
    json["modules"].push_back(json["modules"][0]);
    Reject([&] { DecodeModuleLock(json.dump()); }, ModuleErrorCode::InvalidManifest);
    json = nlohmann::json::parse(text);
    json["imports"][0]["to_module"] = "Missing";
    Reject([&] { DecodeModuleLock(json.dump()); }, ModuleErrorCode::InvalidManifest);
    json = nlohmann::json::parse(text);
    json["modules"][0]["exports"][0]["native_symbol"] = -1;
    Reject([&] { DecodeModuleLock(json.dump()); }, ModuleErrorCode::InvalidManifest);
    const ModuleEntryRequest entry{"Master", "ui/Main.prism#Main"};
    auto context = Context();
    context.capabilities.push_back("Gpu");
    auto other = ResolveModules(Index(), Application(), std::span(&entry, 1), context);
    Reject([&] { VerifyModuleLock(lock, *other); }, ModuleErrorCode::LockMismatch);
    context = Context();
    context.compiler_digest = DigestContent("another compiler");
    other = ResolveModules(Index(), Application(), std::span(&entry, 1), context);
    Reject([&] { VerifyModuleLock(lock, *other); }, ModuleErrorCode::LockMismatch);
}

void CheckManifest()
{
    const auto manifest = ParseModuleManifest(Files().at("widgets/prism.module.json"));
    assert(manifest.resources.front().source.empty() && manifest.exports.front().name == "Section");
    for (
        const auto json :
        {R"({"id":"A","requires":[],"exports":[],"resources":[],"version":1})",
         R"({"id":"A","id":"B","requires":[],"exports":[],"resources":[]})",
         R"({"id":"A","requires":{},"exports":[],"resources":[]})",
         R"({"id":"A","requires":[{"module":"B"},{"module":"B"}],"exports":[],"resources":[]})",
         R"({"id":"A","requires":[],"exports":[{"name":"X","kind":"component","source":"../escape","symbol":"X"}],"resources":[]})",
         R"({"id":"A","requires":[],"exports":[{"name":"X","kind":"native","source":"x","symbol":"X"}],"resources":[]})"}) {
        try {
            ParseModuleManifest(json);
            assert(false);
        } catch (const ModuleError &) {
        } catch (const SourceError &) {
        }
    }
    std::string deep(40, '[');
    deep += '0';
    deep += std::string(40, ']');
    Reject([&] { ParseModuleManifest(deep); }, ModuleErrorCode::InvalidManifest);
}

CatalogLease Catalog(bool reverse, double default_value = 1)
{
    CatalogBuilder builder;
    builder.AddModule({{"Example"}, {}});
    builder.AddPrimitive({Kind::Box, false});
    for (unsigned n = 0; n < 2; ++n) {
        const unsigned i = reverse ? 2 - n : n + 1;
        PropertyDescriptor property;
        property.key = {{{"Example"}}, {i}};
        property.name = "field" + std::to_string(i);
        property.default_value = default_value;
        builder.AddProperty(property);
        TypeDescriptor type;
        type.key = {{{"Example"}}, {i}};
        type.name = "Type" + std::to_string(i);
        type.properties.push_back(property.key);
        builder.AddType(type);
    }
    return builder.Freeze();
}

void CheckCatalogFingerprint()
{
    assert(CatalogContentDigest(*Catalog(false)) == CatalogContentDigest(*Catalog(true)));
    assert(CatalogContentDigest(*Catalog(false)) != CatalogContentDigest(*Catalog(false, 2)));
    ModuleIndexBuilder builder(Catalog(false));
    builder.AddProvider(std::make_shared<const MemorySourceProvider>(
        SourceProviderId{"a"},
        std::map<std::string, std::string>{
            {"main", "import Example as SDK; export document Main { SDK.Type1() }"}}));
    const ModuleEntryRequest entry{"Main", "main#Main"};
    const auto graph = ResolveModules(builder.Freeze(), {{"App"}, {"a"}, "", {{{"Example"}}}},
                                      std::span(&entry, 1), Context());
    const auto symbol = graph->Resolve(graph->Entries()[0].symbol.source, {"SDK.Type1", {}});
    assert(symbol.native_type.symbol.value == 1);
}

void CheckResourceDefaults()
{
    CatalogBuilder builder;
    builder.AddModule({{"Example"}, {}});
    PropertyDescriptor property;
    property.key = {{{"Example"}}, {1}};
    property.name = "image";
    property.stored_type = StoredValueType::Resource;
    property.type = DslValueType::String;
    property.resource = ResourceContract{};
    property.default_value = prism::contracts::ResourceId{1};
    builder.AddProperty(property);
    Reject([&] { CatalogContentDigest(*builder.Freeze()); }, ModuleErrorCode::InvalidManifest);
}

} // namespace

int main()
{
    CheckLock();
    CheckManifest();
    CheckCatalogFingerprint();
    CheckResourceDefaults();
}
