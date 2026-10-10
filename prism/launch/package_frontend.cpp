#include "package_frontend_p.hpp"
#include "prism/launch/error.hpp"
#include <algorithm>
#include <nlohmann/json.hpp>
#include <set>

namespace prism::launch {
namespace {
using Json = nlohmann::json;

void Require(bool valid, const char *message)
{
    if (!valid) {
        throw LaunchFailure(contracts::LaunchError::InvalidPackage, message);
    }
}

void Keys(const Json &json, std::initializer_list<std::string_view> allowed)
{
    Require(json.is_object(), "Frontend object expected");
    for (const auto &[key, value] : json.items()) {
        (void)value;
        Require(std::find(allowed.begin(), allowed.end(), key) != allowed.end(),
                "Unknown frontend field");
    }
}

std::string Text(const Json &json, const char *key, bool empty = false)
{
    const auto &value = json.at(key);
    Require(value.is_string(), "Frontend string expected");
    auto text = value.get<std::string>();
    Require((empty || !text.empty()) && text.size() <= 4096 && text.find('\0') == text.npos,
            "Invalid frontend string");
    return text;
}

bool Identifier(std::string_view text, bool dotted)
{
    if (text.empty() || text.size() > 128) {
        return false;
    }
    bool first = true;
    for (char c : text) {
        if (dotted && c == '.' && !first) {
            first = true;
        } else if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' ||
                   (!first && c >= '0' && c <= '9')) {
            first = false;
        } else {
            return false;
        }
    }
    return !first;
}

bool Path(std::string_view value, bool empty = false)
{
    if (value.empty()) {
        return empty;
    }
    if (value.front() == '/' || value.back() == '/' || value.find('\\') != value.npos) {
        return false;
    }
    std::size_t start{};
    do {
        const auto end = value.find('/', start);
        const auto part =
            value.substr(start, end == value.npos ? value.size() - start : end - start);
        if (part.empty() || part == "." || part == ".." || part.find('#') != part.npos) {
            return false;
        }
        if (end == value.npos) {
            return true;
        }
        start = end + 1;
    } while (true);
}

void from_json(const Json &json, PackageSource &source)
{
    Keys(json, {"id", "kind", "path"});
    source.id = Text(json, "id");
    Require(Identifier(source.id, true), "Invalid frontend provider ID");
    const auto kind = Text(json, "kind");
    Require(kind == "directory" || kind == "pack", "Invalid frontend source kind");
    source.kind = kind == "directory" ? PackageSourceKind::Directory : PackageSourceKind::Pack;
    source.path = Text(json, "path");
    Require(Path(source.path) ||
                (source.kind == PackageSourceKind::Directory && source.path == "."),
            "Frontend source must remain package relative");
}

void from_json(const Json &json, PackageModule &module)
{
    Keys(json, {"provider", "manifest"});
    module.provider = Text(json, "provider");
    module.manifest = Text(json, "manifest");
    Require(Identifier(module.provider, true) && Path(module.manifest),
            "Invalid frontend module registration");
}

void from_json(const Json &json, PackageResource &mount)
{
    Keys(json, {"authority", "source"});
    mount.authority = Text(json, "authority");
    mount.source = Text(json, "source", true);
    Require(Identifier(mount.authority, true) && Path(mount.source, true),
            "Invalid frontend resource mount");
}

void from_json(const Json &json, PackageFrontend &frontend)
{
    Keys(json, {"application", "provider", "root", "entry", "kind", "requires", "sources",
                "modules", "resources"});
    frontend.application = Text(json, "application");
    frontend.provider = Text(json, "provider");
    frontend.root = Text(json, "root", true);
    frontend.entry = Text(json, "entry");
    const auto kind = Text(json, "kind");
    Require(Identifier(frontend.application, true) && Identifier(frontend.provider, true) &&
                Path(frontend.root, true) && (kind == "view" || kind == "loading"),
            "Invalid frontend entry identity");
    frontend.kind = kind == "view" ? PackageFrontendKind::View : PackageFrontendKind::Loading;
    const auto fragment = frontend.entry.find('#');
    Require(Path(std::string_view(frontend.entry).substr(0, fragment)) &&
                (fragment == frontend.entry.npos ||
                 Identifier(std::string_view(frontend.entry).substr(fragment + 1), false)),
            "Invalid frontend entry path or export");

    const auto &dependencies = json.at("requires");
    const auto &sources = json.at("sources");
    const auto &modules = json.at("modules");
    Require(dependencies.is_array() && dependencies.size() <= 64 && sources.is_array() &&
                !sources.empty() && sources.size() <= 16 && modules.is_array() &&
                modules.size() <= 64,
            "Frontend registration count outside limits");
    std::set<std::string> ids;
    for (const auto &value : dependencies) {
        Require(value.is_string(), "Dependency must be a module ID");
        auto id = value.get<std::string>();
        Require(Identifier(id, true) && id != frontend.application && ids.insert(id).second,
                "Invalid or duplicate frontend dependency");
        frontend.dependencies.push_back(std::move(id));
    }
    ids.clear();
    for (const auto &value : sources) {
        PackageSource source;
        from_json(value, source);
        Require(ids.insert(source.id).second, "Duplicate frontend provider ID");
        frontend.sources.push_back(std::move(source));
    }
    Require(ids.contains(frontend.provider), "Missing application provider");
    std::set<std::pair<std::string, std::string>> registrations;
    for (const auto &value : modules) {
        PackageModule module;
        from_json(value, module);
        Require(ids.contains(module.provider) &&
                    registrations.emplace(module.provider, module.manifest).second,
                "Invalid or duplicate module registration");
        frontend.modules.push_back(std::move(module));
    }
    const auto &resources = json.at("resources");
    Require(resources.is_array() && resources.size() <= 64, "Invalid resource mount count");
    std::set<std::string> authorities;
    for (const auto &value : resources) {
        PackageResource mount;
        from_json(value, mount);
        Require(authorities.insert(mount.authority).second, "Duplicate resource authority");
        frontend.resources.push_back(std::move(mount));
    }
}
} // namespace

void ParsePackageFrontends(const Json &json, PackageFrontend &master,
                           std::optional<PackageFrontend> &preview)
{
    Keys(json, {"master", "preview"});
    from_json(json.at("master"), master);
    if (json.contains("preview")) {
        PackageFrontend value;
        from_json(json.at("preview"), value);
        Require(value.kind == PackageFrontendKind::View, "Preview requires a View entry");
        preview = std::move(value);
    }
}
} // namespace prism::launch
