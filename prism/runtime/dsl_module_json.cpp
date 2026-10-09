#include "dsl_module_json_p.hpp"
#include <algorithm>
#include <functional>
#include <set>

namespace prism::runtime {
ModuleError::ModuleError(ModuleErrorCode code, std::string message, SourceOrigin origin,
                         SourceSpan span)
    : CompilerError(origin, span, std::move(message)), code_(code)
{
}

ModuleErrorCode ModuleError::Code() const noexcept
{
    return code_;
}

namespace module_detail {
void Require(bool condition, std::string message)
{
    if (!condition) {
        throw ModuleError(ModuleErrorCode::InvalidManifest, std::move(message));
    }
}

bool Identifier(std::string_view text)
{
    const auto first = [](unsigned char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
    };
    return !text.empty() && text.size() <= 128 && first(text.front()) &&
           std::all_of(text.begin(), text.end(),
                       [&](unsigned char c) { return first(c) || (c >= '0' && c <= '9'); });
}

bool ModuleName(std::string_view text)
{
    if (text.empty() || text.size() > 256) {
        return false;
    }
    std::size_t start{};
    for (;;) {
        const auto end = text.find('.', start);
        if (!Identifier(text.substr(start, end == text.npos ? text.size() - start : end - start))) {
            return false;
        }
        if (end == text.npos) {
            return true;
        }
        start = end + 1;
    }
}

std::string ParentPath(std::string_view path)
{
    const auto slash = path.rfind('/');
    return slash == path.npos ? "" : std::string(path.substr(0, slash));
}

std::string JoinPath(std::string_view root, std::string_view relative)
{
    auto path = NormalizeSourcePath(relative);
    return root.empty() ? path : std::string(root) + '/' + path;
}

class JsonGuard {
public:
    bool operator()(int depth, Json::parse_event_t event, Json &value)
    {
        Require(depth <= 32, "JSON depth exceeds 32");
        if (event == Json::parse_event_t::object_start) {
            keys_.emplace_back();
        } else if (event == Json::parse_event_t::key) {
            Require(!keys_.empty() && keys_.back().insert(value.get<std::string>()).second,
                    "Duplicate JSON key");
        } else if (event == Json::parse_event_t::object_end) {
            keys_.pop_back();
        }
        return true;
    }

private:
    std::vector<std::set<std::string>> keys_;
};

Json StrictJson(std::string_view text)
{
    Require(text.size() <= SourceProvider::max_bytes && ValidSourceUtf8(text),
            "Invalid JSON source size/encoding");
    JsonGuard guard;
    try {
        return Json::parse(text, std::ref(guard));
    } catch (const Json::exception &error) {
        throw ModuleError(ModuleErrorCode::InvalidManifest, error.what());
    }
}

void Fields(const Json &json, std::initializer_list<std::string_view> names)
{
    Require(json.is_object() && json.size() == names.size(), "Missing or unknown JSON field");
    for (const auto name : names) {
        Require(json.contains(name), "Missing JSON field: " + std::string(name));
    }
}

std::string String(const Json &json)
{
    Require(json.is_string(), "Expected JSON string");
    auto result = json.get<std::string>();
    Require(result.size() <= 8193 && ValidSourceUtf8(result), "Invalid JSON string");
    return result;
}
} // namespace module_detail

using namespace module_detail;

void from_json(const Json &json, ModuleRequirement &value)
{
    Fields(json, {"module"});
    value.module.value = String(json.at("module"));
    Require(ModuleName(value.module.value), "Invalid required module name");
}

void from_json(const Json &json, ModuleExport &value)
{
    Fields(json, {"name", "kind", "source", "symbol"});
    value.name = String(json.at("name"));
    value.source = NormalizeSourcePath(String(json.at("source")));
    value.symbol = String(json.at("symbol"));
    const auto kind = String(json.at("kind"));
    Require(Identifier(value.name) && Identifier(value.symbol), "Invalid export name");
    if (kind == "component") {
        value.kind = ModuleSymbolKind::Component;
    } else if (kind == "constant") {
        value.kind = ModuleSymbolKind::Constant;
    } else if (kind == "document") {
        value.kind = ModuleSymbolKind::Document;
    } else {
        Require(false, "Invalid source export kind");
    }
}

void to_json(Json &json, const ModuleResourceMount &value)
{
    json = Json{{"authority", value.authority}, {"source", value.source}};
}

void from_json(const Json &json, ModuleResourceMount &value)
{
    Fields(json, {"authority", "source"});
    value.authority = String(json.at("authority"));
    value.source = NormalizeSourcePath(String(json.at("source")), true);
    Require(ModuleName(value.authority), "Invalid resource authority");
}

void from_json(const Json &json, ModuleManifest &value)
{
    Fields(json, {"id", "requires", "exports", "resources"});
    value.id.value = String(json.at("id"));
    Require(ModuleName(value.id.value), "Invalid module name");
    for (const auto field : {"requires", "exports", "resources"}) {
        Require(json.at(field).is_array() && json.at(field).size() <= 1024,
                "Invalid manifest array");
    }
    value.requires_modules = json.at("requires").get<std::vector<ModuleRequirement>>();
    value.exports = json.at("exports").get<std::vector<ModuleExport>>();
    value.resources = json.at("resources").get<std::vector<ModuleResourceMount>>();
    std::set<ModuleId> dependencies;
    std::set<std::string> exports, authorities;
    for (const auto &item : value.requires_modules) {
        Require(dependencies.insert(item.module).second, "Duplicate required module");
    }
    for (const auto &item : value.exports) {
        Require(exports.insert(item.name).second, "Duplicate public export");
    }
    for (const auto &item : value.resources) {
        Require(authorities.insert(item.authority).second, "Duplicate resource authority");
    }
}

ModuleManifest ParseModuleManifest(std::string_view json)
{
    try {
        return StrictJson(json).get<ModuleManifest>();
    } catch (const Json::exception &error) {
        throw ModuleError(ModuleErrorCode::InvalidManifest, error.what());
    }
}
} // namespace prism::runtime
