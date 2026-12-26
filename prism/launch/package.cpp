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

} // namespace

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
    bool hidden{false};
    PackageFrontend master;
    std::optional<PackageFrontend> preview;
    std::optional<LumenUiPackage> lumen_ui;
    std::optional<LayerManifestSpec> layer;
    std::string module;
    std::string assets{"assets"};
    std::vector<std::string> capabilities;
    std::optional<ManifestWindow> window;
};

static LumenUiPackage ParseLumenUi(const Json &json)
{
    Keys(json, {"entry", "preview", "ir_cache", "decoration_entry", "decoration_ir_cache"});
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
    if (json.contains("decoration_entry")) {
        ui.decoration_entry = Text(json, "decoration_entry");
        Require(Relative(*ui.decoration_entry), "Lumen decoration_entry path must be relative");
    }
    if (json.contains("decoration_ir_cache")) {
        ui.decoration_ir_cache = Text(json, "decoration_ir_cache");
        Require(Relative(*ui.decoration_ir_cache),
                "Lumen decoration_ir_cache path must be relative");
    }
    return ui;
}

static contracts::LayerPlane ParseLayerPlane(std::string_view name)
{
    if (name == "background") {
        return contracts::LayerPlane::Background;
    }
    if (name == "bottom") {
        return contracts::LayerPlane::Bottom;
    }
    if (name == "top") {
        return contracts::LayerPlane::Top;
    }
    if (name == "overlay") {
        return contracts::LayerPlane::Overlay;
    }
    throw LaunchFailure(contracts::LaunchError::InvalidPackage, "Unknown layer plane");
}

static contracts::LayerAnchor ParseLayerAnchorToken(std::string_view name)
{
    if (name == "top") {
        return contracts::LayerAnchor::Top;
    }
    if (name == "bottom") {
        return contracts::LayerAnchor::Bottom;
    }
    if (name == "left") {
        return contracts::LayerAnchor::Left;
    }
    if (name == "right") {
        return contracts::LayerAnchor::Right;
    }
    throw LaunchFailure(contracts::LaunchError::InvalidPackage, "Unknown layer anchor edge");
}

static contracts::LayerKeyboardMode ParseKeyboardMode(std::string_view name)
{
    if (name == "none") {
        return contracts::LayerKeyboardMode::None;
    }
    if (name == "exclusive") {
        return contracts::LayerKeyboardMode::Exclusive;
    }
    if (name == "on_demand") {
        return contracts::LayerKeyboardMode::OnDemand;
    }
    throw LaunchFailure(contracts::LaunchError::InvalidPackage, "Unknown layer keyboard mode");
}

static std::uint32_t OptionalLayerDimension(const Json &json, const char *key)
{
    if (!json.contains(key)) {
        return 0U;
    }
    const auto &value = json.at(key);
    Require(value.is_number_integer(), "Layer dimension must be an integer");
    const auto n = value.get<std::int64_t>();
    Require(n >= 0 && n <= 8192, "Layer dimension out of range");
    return static_cast<std::uint32_t>(n);
}

static std::int32_t OptionalLayerSigned(const Json &json, const char *key)
{
    if (!json.contains(key)) {
        return 0;
    }
    const auto &value = json.at(key);
    Require(value.is_number_integer(), "Layer margin must be an integer");
    const auto n = value.get<std::int64_t>();
    Require(n >= -4096 && n <= 4096, "Layer margin out of range");
    return static_cast<std::int32_t>(n);
}

static LayerManifestSpec ParseLayerManifest(const Json &json)
{
    Keys(json, {"namespace", "plane", "anchor", "exclusive_zone", "exclusive_edge", "width",
                "height", "width_token", "height_token", "bleed_token", "margin_top",
                "margin_right", "margin_bottom", "margin_left", "keyboard_interactivity"});
    LayerManifestSpec spec;
    spec.namespace_name = Text(json, "namespace");
    Require(ValidAppId(spec.namespace_name), "Invalid layer namespace");
    spec.plane = ParseLayerPlane(Text(json, "plane"));

    if (json.contains("anchor")) {
        const auto &anchors = json.at("anchor");
        Require(anchors.is_array() && anchors.size() <= 4U, "Invalid layer anchor array");
        for (const auto &entry : anchors) {
            Require(entry.is_string(), "Layer anchor must be a string");
            spec.anchor |= static_cast<std::uint8_t>(
                ParseLayerAnchorToken(entry.get_ref<const std::string &>()));
        }
    }
    if (json.contains("exclusive_zone")) {
        const auto &ez = json.at("exclusive_zone");
        Require(ez.is_number_integer(), "Layer exclusive_zone must be an integer");
        const auto n = ez.get<std::int64_t>();
        Require(n >= -1 && n <= 4096, "Layer exclusive_zone out of range");
        spec.exclusive_zone = static_cast<std::int32_t>(n);
    }
    if (json.contains("exclusive_edge")) {
        spec.exclusive_edge = Text(json, "exclusive_edge");
        Require(spec.exclusive_edge == "top" || spec.exclusive_edge == "bottom" ||
                    spec.exclusive_edge == "left" || spec.exclusive_edge == "right",
                "Unknown layer exclusive_edge");
    }
    spec.width = OptionalLayerDimension(json, "width");
    spec.height = OptionalLayerDimension(json, "height");
    if (json.contains("width_token")) {
        spec.width_token = Text(json, "width_token");
    }
    if (json.contains("height_token")) {
        spec.height_token = Text(json, "height_token");
    }
    if (json.contains("bleed_token")) {
        spec.bleed_token = Text(json, "bleed_token");
    }
    spec.margin_top = OptionalLayerSigned(json, "margin_top");
    spec.margin_right = OptionalLayerSigned(json, "margin_right");
    spec.margin_bottom = OptionalLayerSigned(json, "margin_bottom");
    spec.margin_left = OptionalLayerSigned(json, "margin_left");
    if (json.contains("keyboard_interactivity")) {
        spec.keyboard_mode = ParseKeyboardMode(Text(json, "keyboard_interactivity"));
    }
    return spec;
}

void from_json(const Json &json, ManifestWindow &window)
{
    Keys(json, {"width", "height"});
    window.width = Dimension(json.at("width"));
    window.height = Dimension(json.at("height"));
}

void from_json(const Json &json, ManifestDocument &document)
{
    Keys(json, {"format_version", "runtime_abi", "app_id", "name", "version", "frontend", "ui",
                "layer", "module", "assets", "capabilities", "window", "icon", "accent", "hidden"});
    if (json.contains("icon")) {
        (void)Text(json, "icon");
    }
    if (json.contains("accent")) {
        (void)Text(json, "accent");
    }
    if (json.contains("hidden")) {
        Require(json.at("hidden").is_boolean(), "Manifest hidden must be a boolean");
        document.hidden = json.at("hidden").get<bool>();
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

    if (json.contains("layer")) {
        document.layer = ParseLayerManifest(json.at("layer"));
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
    manifest.hidden = document.hidden;
    manifest.master = document.master;
    manifest.preview = document.preview;
    manifest.lumen_ui = document.lumen_ui;
    manifest.layer = document.layer;
    manifest.module = document.module;
    manifest.assets = document.assets;
    manifest.capabilities = document.capabilities;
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

static std::uint32_t ResolveThemeDimensionPx(const contracts::ThemeSnapshot &theme,
                                             std::uint32_t literal, std::string_view token,
                                             double max_v) noexcept
{
    if (!token.empty()) {
        if (const auto val = contracts::ThemeNumberValue(theme, token)) {
            return static_cast<std::uint32_t>(std::clamp(std::round(*val), 0.0, max_v));
        }
    }
    return literal;
}

contracts::LayerSurfaceConfig
ResolveLayerSurfaceConfig(const LayerManifestSpec &spec,
                          const contracts::ThemeSnapshot &theme) noexcept
{
    contracts::LayerSurfaceConfig out;
    out.namespace_name = spec.namespace_name;
    out.layer = spec.plane;
    out.anchor = spec.anchor;
    out.margin_top = spec.margin_top;
    out.margin_right = spec.margin_right;
    out.margin_bottom = spec.margin_bottom;
    out.margin_left = spec.margin_left;
    out.keyboard_mode = spec.keyboard_mode;

    const std::uint32_t base_w =
        ResolveThemeDimensionPx(theme, spec.width, spec.width_token, 8192.0);
    const std::uint32_t base_h =
        ResolveThemeDimensionPx(theme, spec.height, spec.height_token, 4096.0);
    const std::uint32_t bleed = ResolveThemeDimensionPx(theme, 0U, spec.bleed_token, 256.0);

    const bool horizontal_edge = (spec.exclusive_edge == "top" || spec.exclusive_edge == "bottom");
    const bool vertical_edge = (spec.exclusive_edge == "left" || spec.exclusive_edge == "right");

    out.width = vertical_edge ? std::min<std::uint32_t>(8192U, base_w + bleed) : base_w;
    out.height = horizontal_edge ? std::min<std::uint32_t>(4096U, base_h + bleed) : base_h;

    if (spec.exclusive_zone) {
        out.exclusive_zone = *spec.exclusive_zone;
    } else if (horizontal_edge) {
        out.exclusive_zone = static_cast<std::int32_t>(base_h);
    } else if (vertical_edge) {
        out.exclusive_zone = static_cast<std::int32_t>(base_w);
    } else {
        out.exclusive_zone = 0;
    }
    return out;
}
} // namespace prism::launch
