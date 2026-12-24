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
    PackageFrontend master;
    std::optional<PackageFrontend> preview;
    std::optional<LumenUiPackage> lumen_ui;
    std::optional<ShellManifestSpec> shell;
    std::string module;
    std::string assets{"assets"};
    std::vector<std::string> capabilities;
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

static contracts::SurfaceLayer ParseSurfaceLayer(std::string_view name)
{
    if (name == "background") {
        return contracts::SurfaceLayer::Background;
    }
    if (name == "chrome") {
        return contracts::SurfaceLayer::Chrome;
    }
    if (name == "overlay") {
        return contracts::SurfaceLayer::Overlay;
    }
    throw LaunchFailure(contracts::LaunchError::InvalidPackage, "Unknown shell surface layer");
}

static contracts::ShellAnchor ParseShellAnchorToken(std::string_view name)
{
    if (name == "top") {
        return contracts::ShellAnchor::Top;
    }
    if (name == "bottom") {
        return contracts::ShellAnchor::Bottom;
    }
    if (name == "left") {
        return contracts::ShellAnchor::Left;
    }
    if (name == "right") {
        return contracts::ShellAnchor::Right;
    }
    throw LaunchFailure(contracts::LaunchError::InvalidPackage, "Unknown shell anchor edge");
}

static contracts::ShellExclusiveEdge ParseExclusiveEdge(std::string_view name)
{
    if (name == "none") {
        return contracts::ShellExclusiveEdge::None;
    }
    if (name == "top") {
        return contracts::ShellExclusiveEdge::Top;
    }
    if (name == "bottom") {
        return contracts::ShellExclusiveEdge::Bottom;
    }
    if (name == "left") {
        return contracts::ShellExclusiveEdge::Left;
    }
    if (name == "right") {
        return contracts::ShellExclusiveEdge::Right;
    }
    throw LaunchFailure(contracts::LaunchError::InvalidPackage, "Unknown shell exclusive edge");
}

static contracts::ShellPolicyFlags ParseShellPolicyToken(std::string_view name)
{
    if (name == "hide_in_fullscreen") {
        return contracts::ShellPolicyFlags::HideInFullscreen;
    }
    if (name == "hide_in_immersive") {
        return contracts::ShellPolicyFlags::HideInImmersive;
    }
    if (name == "recovery_reveal") {
        return contracts::ShellPolicyFlags::RecoveryReveal;
    }
    if (name == "layout_control") {
        return contracts::ShellPolicyFlags::LayoutControl;
    }
    if (name == "workspace_control") {
        return contracts::ShellPolicyFlags::WorkspaceControl;
    }
    if (name == "menu_anchor") {
        return contracts::ShellPolicyFlags::MenuAnchor;
    }
    if (name == "no_focus") {
        return contracts::ShellPolicyFlags::NoFocus;
    }
    if (name == "singleton_slot") {
        return contracts::ShellPolicyFlags::SingletonSlot;
    }
    throw LaunchFailure(contracts::LaunchError::InvalidPackage, "Unknown shell policy token");
}

static std::uint16_t OptionalShellDimension(const Json &json, const char *key)
{
    if (!json.contains(key)) {
        return 0U;
    }
    const auto &value = json.at(key);
    Require(value.is_number_integer(), "Shell dimension must be an integer");
    const auto n = value.get<std::int64_t>();
    Require(n >= 0 && n <= 8192, "Shell dimension out of range");
    return static_cast<std::uint16_t>(n);
}

static ShellManifestSpec ParseShellManifest(const Json &json)
{
    Keys(json, {"slot", "layer", "anchor", "exclusive_edge", "width", "height",
                "exclusive_thickness", "width_token", "height_token", "bleed_token", "policies"});
    ShellManifestSpec spec;
    spec.slot = Text(json, "slot");
    Require(ValidAppId(spec.slot), "Invalid shell slot identifier");
    spec.layer = ParseSurfaceLayer(Text(json, "layer"));

    if (json.contains("anchor")) {
        const auto &anchors = json.at("anchor");
        Require(anchors.is_array() && anchors.size() <= 4U, "Invalid shell anchor array");
        for (const auto &entry : anchors) {
            Require(entry.is_string(), "Shell anchor must be a string");
            spec.anchor |= static_cast<std::uint8_t>(
                ParseShellAnchorToken(entry.get_ref<const std::string &>()));
        }
    }
    if (json.contains("exclusive_edge")) {
        spec.exclusive_edge = ParseExclusiveEdge(Text(json, "exclusive_edge"));
    }
    spec.width = OptionalShellDimension(json, "width");
    spec.height = OptionalShellDimension(json, "height");
    spec.exclusive_thickness = OptionalShellDimension(json, "exclusive_thickness");
    if (json.contains("width_token")) {
        spec.width_token = Text(json, "width_token");
    }
    if (json.contains("height_token")) {
        spec.height_token = Text(json, "height_token");
    }
    if (json.contains("bleed_token")) {
        spec.bleed_token = Text(json, "bleed_token");
    }
    if (json.contains("policies")) {
        const auto &policies = json.at("policies");
        Require(policies.is_array() && policies.size() <= 16U, "Invalid shell policies array");
        for (const auto &entry : policies) {
            Require(entry.is_string(), "Shell policy must be a string");
            spec.policies |= static_cast<std::uint32_t>(
                ParseShellPolicyToken(entry.get_ref<const std::string &>()));
        }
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
                "shell", "module", "assets", "capabilities", "window", "icon", "accent", "hidden"});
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

    if (json.contains("shell")) {
        document.shell = ParseShellManifest(json.at("shell"));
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
    manifest.shell = document.shell;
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

contracts::ShellSurfaceSpec ResolveShellSurfaceSpec(const ShellManifestSpec &spec,
                                                    const contracts::ThemeSnapshot &theme) noexcept
{
    contracts::ShellSurfaceSpec out;
    out.slot_key = contracts::ComputeShellSlotKey(spec.slot);
    out.layer = spec.layer;
    out.anchor = spec.anchor;
    out.exclusive_edge = spec.exclusive_edge;
    out.policies = spec.policies;

    auto resolve_px = [&theme](std::uint16_t literal, std::string_view token,
                               double max_v) noexcept -> std::uint16_t {
        if (!token.empty()) {
            if (const auto val = contracts::ThemeNumberValue(theme, token)) {
                return static_cast<std::uint16_t>(std::clamp(std::round(*val), 0.0, max_v));
            }
        }
        return literal;
    };

    const std::uint16_t base_w = resolve_px(spec.width, spec.width_token, 8192.0);
    const std::uint16_t base_h = resolve_px(spec.height, spec.height_token, 4096.0);
    const std::uint16_t bleed = resolve_px(0U, spec.bleed_token, 256.0);

    const bool horizontal_edge = spec.exclusive_edge == contracts::ShellExclusiveEdge::Top ||
                                 spec.exclusive_edge == contracts::ShellExclusiveEdge::Bottom;
    const bool vertical_edge = spec.exclusive_edge == contracts::ShellExclusiveEdge::Left ||
                               spec.exclusive_edge == contracts::ShellExclusiveEdge::Right;

    out.width =
        vertical_edge ? static_cast<std::uint16_t>(std::min<int>(8192, base_w + bleed)) : base_w;
    out.height =
        horizontal_edge ? static_cast<std::uint16_t>(std::min<int>(4096, base_h + bleed)) : base_h;

    if (spec.exclusive_edge != contracts::ShellExclusiveEdge::None) {
        out.exclusive_thickness = spec.exclusive_thickness > 0U
                                      ? spec.exclusive_thickness
                                      : (horizontal_edge ? base_h : (vertical_edge ? base_w : 0U));
    }
    return out;
}
} // namespace prism::launch
