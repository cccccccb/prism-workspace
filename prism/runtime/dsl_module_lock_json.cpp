#include "dsl_module_lock_p.hpp"

namespace prism::runtime {
using namespace module_detail;

namespace {
std::string Digest(const Json &value)
{
    const auto text = String(value);
    Require(ParseDigestHex(text) != ContentDigest{}, "Empty content digest");
    return text;
}

std::uint64_t Unsigned(const Json &value)
{
    Require(value.is_number_unsigned(), "Expected unsigned integer");
    return value.get<std::uint64_t>();
}

template <typename T> std::vector<T> Array(const Json &json, std::size_t limit)
{
    Require(json.is_array() && json.size() <= limit, "Lock array exceeds budget or has wrong type");
    return json.get<std::vector<T>>();
}

std::vector<std::string> Names(const std::vector<ModuleId> &modules)
{
    std::vector<std::string> result;
    for (const auto &module : modules) {
        result.push_back(module.value);
    }
    return result;
}
} // namespace

void to_json(Json &json, const LockedExport &value)
{
    json = Json{{"name", value.name},
                {"kind", value.kind},
                {"path", value.path},
                {"symbol", value.symbol},
                {"native_symbol", value.native_symbol}};
}

void from_json(const Json &json, LockedExport &value)
{
    Fields(json, {"name", "kind", "path", "symbol", "native_symbol"});
    value.name = String(json.at("name"));
    const auto kind = Unsigned(json.at("kind"));
    Require(kind <= static_cast<unsigned>(ModuleSymbolKind::Document) ||
                kind == static_cast<unsigned>(ModuleSymbolKind::ValueType) ||
                kind == static_cast<unsigned>(ModuleSymbolKind::Extension) ||
                kind == static_cast<unsigned>(ModuleSymbolKind::Geometry) ||
                kind == static_cast<unsigned>(ModuleSymbolKind::Domain),
            "Invalid lock symbol kind");
    value.kind = static_cast<ModuleSymbolKind>(kind);
    value.path = String(json.at("path"));
    value.symbol = String(json.at("symbol"));
    value.native_symbol = Unsigned(json.at("native_symbol"));
}

void to_json(Json &json, const LockedModule &value)
{
    json = Json{{"id", value.id.value},
                {"native", value.native},
                {"provider", value.provider.value},
                {"root", value.root},
                {"definition", DigestHex(value.definition)},
                {"implementation", DigestHex(value.implementation)},
                {"dependencies", Names(value.dependencies)},
                {"exports", value.exports},
                {"resources", value.resources}};
}

void from_json(const Json &json, LockedModule &value)
{
    Fields(json, {"id", "native", "provider", "root", "definition", "implementation",
                  "dependencies", "exports", "resources"});
    Require(json.at("native").is_boolean(), "Expected native boolean");
    value.id.value = String(json.at("id"));
    value.native = json.at("native").get<bool>();
    value.provider.value = String(json.at("provider"));
    value.root = String(json.at("root"));
    value.definition = ParseDigestHex(Digest(json.at("definition")));
    value.implementation = ParseDigestHex(Digest(json.at("implementation")));
    for (const auto &name : Array<std::string>(json.at("dependencies"), 128)) {
        value.dependencies.push_back({name});
    }
    value.exports = Array<LockedExport>(json.at("exports"), 8192);
    value.resources = Array<ModuleResourceMount>(json.at("resources"), 1024);
}

void to_json(Json &json, const LockedSource &value)
{
    json = Json{{"module", value.module.value},
                {"provider", value.provider.value},
                {"path", value.path},
                {"uri", value.uri},
                {"content", DigestHex(value.content)},
                {"metadata", value.metadata}};
}

void from_json(const Json &json, LockedSource &value)
{
    Fields(json, {"module", "provider", "path", "uri", "content", "metadata"});
    value.module.value = String(json.at("module"));
    value.provider.value = String(json.at("provider"));
    value.path = String(json.at("path"));
    value.uri = String(json.at("uri"));
    value.content = ParseDigestHex(Digest(json.at("content")));
    value.metadata = json.at("metadata").get<SourceMetadata>();
}

void to_json(Json &json, const LockedImport &value)
{
    json = Json{{"from_module", value.from_module.value},
                {"from_path", value.from_path},
                {"alias", value.alias},
                {"to_module", value.to_module.value},
                {"to_path", value.to_path}};
    json["kind"] = value.kind;
}

void from_json(const Json &json, LockedImport &value)
{
    Fields(json, {"from_module", "from_path", "alias", "to_module", "to_path", "kind"});
    value.from_module.value = String(json.at("from_module"));
    value.from_path = String(json.at("from_path"));
    value.alias = String(json.at("alias"));
    value.to_module.value = String(json.at("to_module"));
    value.to_path = String(json.at("to_path"));
    const auto kind = Unsigned(json.at("kind"));
    Require(kind <= static_cast<unsigned>(SyntaxImportKind::Resource), "Invalid import kind");
    value.kind = static_cast<SyntaxImportKind>(kind);
}

void to_json(Json &json, const LockedResource &value)
{
    json = Json{{"module", value.module.value},
                {"provider", value.provider.value},
                {"path", value.path},
                {"content", DigestHex(value.content)},
                {"byte_size", value.byte_size},
                {"kind", value.kind},
                {"media_type", value.media_type},
                {"metadata", value.metadata}};
}

void from_json(const Json &json, LockedResource &value)
{
    Fields(json, {"module", "provider", "path", "content", "byte_size", "kind", "media_type",
                  "metadata"});
    value.module.value = String(json.at("module"));
    value.provider.value = String(json.at("provider"));
    value.path = String(json.at("path"));
    value.content = ParseDigestHex(Digest(json.at("content")));
    value.byte_size = Unsigned(json.at("byte_size"));
    Require(Unsigned(json.at("kind")) == static_cast<unsigned>(ResourceKind::Binary),
            "Expected opaque data resource");
    value.kind = ResourceKind::Binary;
    value.media_type = String(json.at("media_type"));
    value.metadata = json.at("metadata").get<SourceMetadata>();
}

void to_json(Json &json, const LockedEntry &value)
{
    json = Json{{"role", value.role},
                {"module", value.module.value},
                {"path", value.path},
                {"symbol", value.symbol}};
}

void from_json(const Json &json, LockedEntry &value)
{
    Fields(json, {"role", "module", "path", "symbol"});
    value.role = String(json.at("role"));
    value.module.value = String(json.at("module"));
    value.path = String(json.at("path"));
    value.symbol = String(json.at("symbol"));
}

void to_json(Json &json, const ModuleContentLock &value)
{
    json = Json{{"catalog", DigestHex(value.catalog)},
                {"compiler", DigestHex(value.compiler)},
                {"capabilities", value.capabilities},
                {"modules", value.modules},
                {"sources", value.sources},
                {"imports", value.imports},
                {"entries", value.entries},
                {"data", value.data}};
}

void from_json(const Json &json, ModuleContentLock &value)
{
    Fields(json, {"catalog", "compiler", "capabilities", "modules", "sources", "imports", "entries",
                  "data"});
    value.catalog = ParseDigestHex(Digest(json.at("catalog")));
    value.compiler = ParseDigestHex(Digest(json.at("compiler")));
    value.capabilities = Array<std::string>(json.at("capabilities"), 128);
    value.modules = Array<LockedModule>(json.at("modules"), 128);
    value.sources = Array<LockedSource>(json.at("sources"), 256);
    value.imports = Array<LockedImport>(json.at("imports"), 2048);
    value.entries = Array<LockedEntry>(json.at("entries"), 32);
    value.data = Array<LockedResource>(json.at("data"), 256);
}

std::string EncodeModuleLock(const ModuleContentLock &lock)
{
    ValidateLock(lock);
    auto text = Json(lock).dump();
    Require(text.size() <= SourceProvider::max_bytes, "Content lock exceeds 1 MiB");
    return text;
}

ModuleContentLock DecodeModuleLock(std::string_view json)
{
    try {
        auto lock = StrictJson(json).get<ModuleContentLock>();
        ValidateLock(lock);
        return lock;
    } catch (const Json::exception &error) {
        throw ModuleError(ModuleErrorCode::InvalidManifest, error.what());
    }
}
} // namespace prism::runtime
