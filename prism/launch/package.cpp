#include "prism/launch/package.hpp"
#include "package_frontend_p.hpp"
#include "prism/launch/error.hpp"
#include <algorithm>
#include <array>
#include <fstream>
#include <functional>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <vector>

namespace prism::launch {
namespace {
using Json = nlohmann::json;
constexpr std::size_t kManifestLimit = 65536;

void Require(bool condition, const char *reason)
{
    if (!condition) {
        throw LaunchFailure(contracts::LaunchError::InvalidPackage, reason);
    }
}

void Keys(const Json &object, std::initializer_list<std::string_view> allowed)
{
    Require(object.is_object(), "Manifest object expected");
    for (const auto &[key, value] : object.items()) {
        (void)value;
        Require(std::find(allowed.begin(), allowed.end(), key) != allowed.end(),
                "Unknown manifest field");
    }
}

std::string Text(const Json &object, const char *key)
{
    const auto &value = object.at(key);
    Require(value.is_string(), "Manifest string expected");
    auto text = value.get<std::string>();
    Require(!text.empty() && text.size() <= 4096 && text.find('\0') == std::string::npos,
            "Invalid manifest string");
    return text;
}

bool Relative(const std::string &value)
{
    std::filesystem::path path(value);
    if (path.empty() || path.is_absolute() || value.find('\\') != std::string::npos) {
        return false;
    }
    for (const auto &part : path) {
        if (part == "..") {
            return false;
        }
    }
    return true;
}

int Dimension(const Json &value)
{
    Require(value.is_number_integer(), "Window dimensions must be integers");
    Require(value >= 1 && value <= 4096, "Window dimension outside 1..4096");
    return value.get<int>();
}

std::filesystem::path Resolve(const std::filesystem::path &root, const std::string &relative,
                              bool directory)
{
    const auto resolved = std::filesystem::canonical(root / relative);
    auto a = root.begin(), b = resolved.begin();
    for (; a != root.end() && b != resolved.end() && *a == *b; ++a, ++b) {
    }
    Require(a == root.end(), "Package resource escapes its root");
    Require(directory ? std::filesystem::is_directory(resolved)
                      : std::filesystem::is_regular_file(resolved),
            "Package resource has wrong file type");
    return resolved;
}

struct SandboxProfileEntry {
    std::string_view name;
    SandboxProfile profile;
};

constexpr std::array<SandboxProfileEntry, 2> kSandboxProfiles = {{
    {"app", SandboxProfile::App},
    {"system", SandboxProfile::System},
}};

} // namespace

std::string_view SandboxProfileName(SandboxProfile profile) noexcept
{
    for (const auto &entry : kSandboxProfiles) {
        if (entry.profile == profile) {
            return entry.name;
        }
    }
    return "app";
}

std::optional<SandboxProfile> ParseSandboxProfile(std::string_view name) noexcept
{
    for (const auto &entry : kSandboxProfiles) {
        if (entry.name == name) {
            return entry.profile;
        }
    }
    return std::nullopt;
}

bool ValidAppId(std::string_view id)
{
    auto letter = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    };
    if (id.empty() || id.size() > 128 || !letter(id.front())) {
        return false;
    }
    return std::all_of(id.begin(), id.end(), [&](char c) {
        return letter(c) || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
    });
}

namespace {
class ManifestParseGuard {
public:
    bool operator()(int depth, Json::parse_event_t event, Json &value)
    {
        Require(depth <= 16, "Manifest nesting outside limit");
        switch (event) {
        case Json::parse_event_t::object_start:
            keys_.emplace_back();
            break;
        case Json::parse_event_t::key:
            if (!keys_.back().insert(value.get<std::string>()).second) {
                duplicate_ = true;
            }
            break;
        case Json::parse_event_t::object_end:
            keys_.pop_back();
            break;
        default:
            break;
        }
        return true;
    }

    bool HasDuplicate() const
    {
        return duplicate_;
    }

private:
    std::vector<std::set<std::string>> keys_;
    bool duplicate_{};
};

struct ManifestWindow {
    int width{640};
    int height{400};
};

struct ManifestDocument {
    std::uint32_t format_version{};
    std::uint32_t runtime_abi{};
    std::string app_id;
    std::string name;
    std::string version;
    PackageFrontend master;
    std::optional<PackageFrontend> preview;
    std::optional<LumenUiPackage> lumen_ui;
    std::string module;
    std::string assets{"assets"};
    std::vector<std::string> capabilities;
    SandboxProfile sandbox{SandboxProfile::App};
    std::optional<ManifestWindow> window;
};

static LumenUiPackage ParseLumenUi(const Json &json)
{
    Keys(json, {"entry", "preview", "ir_cache"});
    LumenUiPackage ui;
    ui.entry = Text(json, "entry");
    Require(Relative(ui.entry), "Lumen entry path must be relative");
    if (json.contains("preview")) {
        ui.preview = Text(json, "preview");
        Require(Relative(*ui.preview), "Lumen preview path must be relative");
    }

    if (json.contains("ir_cache")) {
        ui.ir_cache = Text(json, "ir_cache");
        Require(Relative(*ui.ir_cache), "Lumen ir_cache path must be relative");
    }
    return ui;
}

void from_json(const Json &json, ManifestWindow &window)
{
    Keys(json, {"width", "height"});
    window.width = Dimension(json.at("width"));
    window.height = Dimension(json.at("height"));
}

void from_json(const Json &json, ManifestDocument &document)
{
    Keys(json,
         {"format_version", "runtime_abi", "app_id", "name", "version", "frontend", "ui", "module",
          "assets", "capabilities", "sandbox", "window", "icon", "accent", "hidden"});
    if (json.contains("icon")) {
        (void)Text(json, "icon");
    }
    if (json.contains("accent")) {
        (void)Text(json, "accent");
    }
    if (json.contains("hidden")) {
        Require(json.at("hidden").is_boolean(), "Manifest hidden must be a boolean");
    }
    Require(json.at("format_version").is_number_unsigned() &&
                json.at("format_version") == contracts::kAppPackageVersion,
            "Unsupported package format");
    document.format_version = contracts::kAppPackageVersion;
    Require(json.at("runtime_abi").is_number_unsigned(), "Runtime ABI must be an integer");
    if (json.at("runtime_abi") != contracts::kRuntimeAbiVersion) {
        throw LaunchFailure(contracts::LaunchError::UnsupportedAbi, "Unsupported runtime ABI");
    }
    document.runtime_abi = contracts::kRuntimeAbiVersion;

    document.app_id = Text(json, "app_id");
    Require(ValidAppId(document.app_id), "Invalid application ID");
    document.name = Text(json, "name");
    document.version = Text(json, "version");

    const bool has_legacy = json.contains("frontend");
    const bool has_lumen = json.contains("ui");
    Require(has_legacy || has_lumen, "Manifest requires 'ui' or 'frontend'");
    if (has_legacy) {
        ParsePackageFrontends(json.at("frontend"), document.master, document.preview);
    }

    if (has_lumen) {
        document.lumen_ui = ParseLumenUi(json.at("ui"));
    }

    if (json.contains("module")) {
        document.module = Text(json, "module");
        Require(Relative(document.module), "Package module path must be relative");
    } else {
        Require(has_lumen, "Legacy manifest requires 'module'");
    }

    if (json.contains("assets")) {
        document.assets = Text(json, "assets");
        Require(Relative(document.assets), "Package assets path must be relative");
    }

    if (json.contains("capabilities")) {
        const auto &caps = json.at("capabilities");
        Require(caps.is_array() && caps.size() <= 64, "Invalid capabilities list");
        for (const auto &entry : caps) {
            Require(entry.is_string() && !entry.get_ref<const std::string &>().empty(),
                    "Capability name must be a non-empty string");
            document.capabilities.push_back(entry.get<std::string>());
        }
    }

    if (json.contains("sandbox")) {
        const auto parsed = ParseSandboxProfile(Text(json, "sandbox"));
        Require(parsed.has_value(), "Unsupported sandbox profile (expected 'app' or 'system')");
        document.sandbox = *parsed;
    }

    if (json.contains("window")) {
        document.window = json.at("window").get<ManifestWindow>();
    }
}

AppManifest ToManifest(const ManifestDocument &document)
{
    AppManifest manifest;
    manifest.app_id = document.app_id;
    manifest.name = document.name;
    manifest.version = document.version;
    manifest.master = document.master;
    manifest.preview = document.preview;
    manifest.lumen_ui = document.lumen_ui;
    manifest.module = document.module;
    manifest.assets = document.assets;
    manifest.capabilities = document.capabilities;
    manifest.sandbox = document.sandbox;
    if (document.window) {
        manifest.width = document.window->width;
        manifest.height = document.window->height;
    }
    return manifest;
}

AppManifest ParseManifestChecked(std::string_view text)
{
    Require(!text.empty() && text.size() <= kManifestLimit, "Manifest size outside limit");
    ManifestParseGuard guard;
    const auto json = Json::parse(text, std::ref(guard));
    Require(!guard.HasDuplicate(), "Duplicate manifest field");
    return ToManifest(json.get<ManifestDocument>());
}
} // namespace

AppManifest ParseManifest(std::string_view text)
{
    try {
        return ParseManifestChecked(text);
    } catch (const Json::exception &error) {
        throw LaunchFailure(contracts::LaunchError::InvalidPackage, error.what());
    }
}

static AppPackage LoadPackageChecked(const std::filesystem::path &directory)
{
    AppPackage package;
    package.root = std::filesystem::canonical(directory);
    Require(std::filesystem::is_directory(package.root), "Package root must be a directory");
    const auto manifest_file = Resolve(package.root, "manifest.json", false);
    std::ifstream input(manifest_file, std::ios::binary);
    if (!input) {
        throw LaunchFailure(contracts::LaunchError::InvalidPackage, "Cannot read package manifest");
    }
    std::string text(kManifestLimit + 1, '\0');
    input.read(text.data(), static_cast<std::streamsize>(text.size()));
    Require(!input.bad(), "Cannot read package manifest");
    text.resize(static_cast<std::size_t>(input.gcount()));
    package.manifest = ParseManifest(text);
    if (!package.manifest.module.empty()) {
        package.module = Resolve(package.root, package.manifest.module, false);
    }
    if (std::filesystem::exists(package.root / package.manifest.assets)) {
        package.assets = Resolve(package.root, package.manifest.assets, true);
    } else if (!package.manifest.lumen_ui) {
        package.assets = Resolve(package.root, package.manifest.assets, true);
    }
    return package;
}

AppPackage LoadPackage(const std::filesystem::path &directory)
{
    try {
        return LoadPackageChecked(directory);
    } catch (const std::filesystem::filesystem_error &error) {
        throw LaunchFailure(contracts::LaunchError::InvalidPackage, error.what());
    }
}

AppPackage LoadRegisteredPackage(const std::filesystem::path &apps_root, std::string_view app_id)
{
    if (!ValidAppId(app_id)) {
        throw LaunchFailure(contracts::LaunchError::InvalidRequest, "Invalid application ID");
    }
    const auto root = std::filesystem::canonical(apps_root);
    const auto candidate = root / app_id;
    if (!std::filesystem::exists(candidate)) {
        throw LaunchFailure(contracts::LaunchError::UnknownApplication,
                            "Application is not registered");
    }
    const auto resolved = std::filesystem::canonical(candidate);
    auto a = root.begin(), b = resolved.begin();
    for (; a != root.end() && b != resolved.end() && *a == *b; ++a, ++b) {
    }
    if (a != root.end() || resolved == root) {
        throw LaunchFailure(contracts::LaunchError::InvalidPackage,
                            "Application escapes registry root");
    }
    auto package = LoadPackage(resolved);
    if (package.manifest.app_id != app_id) {
        throw LaunchFailure(contracts::LaunchError::InvalidPackage,
                            "Registry application ID mismatch");
    }
    return package;
}
} // namespace prism::launch
