#include "session_manifest_p.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <fstream>
#include <nlohmann/json.hpp>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace prism::session {

namespace {

constexpr const char *kServicesEnvVar = "PRISM_SESSION_SERVICES_DIR";
constexpr std::string_view kJsonExt = ".json";
constexpr std::size_t kTierCount = kStartupTierOrder.size();

template <typename Enum> struct NamedEnumEntry {
    std::string_view name;
    Enum value;
};

constexpr std::array<NamedEnumEntry<ServiceTier>, kTierCount> kTierTable = {{
    {kTierCore, ServiceTier::Core},
    {kTierDesktop, ServiceTier::Desktop},
    {kTierServices, ServiceTier::Services},
}};

constexpr std::array<NamedEnumEntry<ServiceRole>, 2> kRoleTable = {{
    {kRoleCritical, ServiceRole::Critical},
    {kRoleAuxiliary, ServiceRole::Auxiliary},
}};

constexpr std::array<NamedEnumEntry<ReadinessMode>, 2> kReadinessTable = {{
    {kReadinessSpawn, ReadinessMode::Spawn},
    {kReadinessNotify, ReadinessMode::Notify},
}};

constexpr std::array<NamedEnumEntry<ChannelEndpoint>, 2> kEndpointTable = {{
    {kEndpointA, ChannelEndpoint::EndpointA},
    {kEndpointB, ChannelEndpoint::EndpointB},
}};

template <typename Enum, std::size_t N>
std::optional<Enum> LookupEnum(const std::array<NamedEnumEntry<Enum>, N> &table,
                               std::string_view raw) noexcept
{
    for (const auto &entry : table) {
        if (entry.name == raw) {
            return entry.value;
        }
    }
    return std::nullopt;
}

struct ChannelBindingDto {
    std::string name;
    std::string endpoint;
    int target_fd{-1};
};

struct SessionServiceDto {
    std::string id;
    std::string tier;
    std::string executable;
    std::string role;
    bool optional{false};
    bool enabled{true};
    std::string readiness{kReadinessSpawn};
    int ready_timeout_ms{kDefaultReadyTimeoutMs};
    std::vector<std::string> depends_on;
    bool has_channel{false};
    ChannelBindingDto channel;
    std::vector<std::string> args;
};

void from_json(const nlohmann::json &j, ChannelBindingDto &dto)
{
    j.at("name").get_to(dto.name);
    j.at("endpoint").get_to(dto.endpoint);
    j.at("target_fd").get_to(dto.target_fd);
}

void from_json(const nlohmann::json &j, SessionServiceDto &dto)
{
    j.at("id").get_to(dto.id);
    j.at("tier").get_to(dto.tier);
    j.at("executable").get_to(dto.executable);
    j.at("role").get_to(dto.role);
    if (j.contains("optional")) {
        j.at("optional").get_to(dto.optional);
    }
    if (j.contains("enabled")) {
        j.at("enabled").get_to(dto.enabled);
    }
    if (j.contains("readiness")) {
        j.at("readiness").get_to(dto.readiness);
    }
    if (j.contains("ready_timeout_ms")) {
        j.at("ready_timeout_ms").get_to(dto.ready_timeout_ms);
    }
    if (j.contains("depends_on")) {
        j.at("depends_on").get_to(dto.depends_on);
    }
    if (j.contains("channel") && !j.at("channel").is_null()) {
        dto.has_channel = true;
        j.at("channel").get_to(dto.channel);
    }
    if (j.contains("args")) {
        j.at("args").get_to(dto.args);
    }
}

struct VariableBinding {
    std::string_view token;
    std::string_view value;
};

struct ServiceMeta {
    ServiceTier tier{ServiceTier::Services};
    bool optional{false};
};

struct ChannelPairState {
    bool has_a{false};
    bool has_b{false};
};

struct ManifestLoadState {
    std::array<std::vector<SessionServiceSpec>, kTierCount> tier_buckets;
    std::unordered_map<std::string, ServiceMeta> meta_by_id;
    std::unordered_map<std::string, ChannelPairState> channels;
    std::size_t total_count{0};
};

std::string ExpandVariables(std::string_view input, const SessionVariables &vars)
{
    const VariableBinding bindings[] = {
        {"${bin_dir}", vars.bin_dir},
        {"${share_dir}", vars.share_dir},
        {"${apps_root}", vars.apps_root},
        {"${themes_root}", vars.themes_root},
        {"${theme_id}", vars.theme_id},
        {"${color_scheme}", vars.color_scheme},
        {"${scanout}", vars.scanout},
        {"${parent_pid}", vars.parent_pid},
        {"${wayland_display}", vars.wayland_display},
    };

    std::string result(input);
    for (const auto &binding : bindings) {
        std::size_t pos = 0;
        while ((pos = result.find(binding.token, pos)) != std::string::npos) {
            result.replace(pos, binding.token.size(), binding.value);
            pos += binding.value.size();
        }
    }

    return result;
}

bool RegisterChannelEndpoint(const ChannelBinding &ch,
                             std::unordered_map<std::string, ChannelPairState> &channels,
                             std::string *diagnostic)
{
    ChannelPairState &state = channels[ch.name];
    if (ch.endpoint == ChannelEndpoint::EndpointA) {
        if (state.has_a) {
            if (diagnostic) {
                *diagnostic = "Duplicate endpoint 'a' for channel '" + ch.name + "'";
            }
            return false;
        }
        state.has_a = true;
    } else if (ch.endpoint == ChannelEndpoint::EndpointB) {
        if (state.has_b) {
            if (diagnostic) {
                *diagnostic = "Duplicate endpoint 'b' for channel '" + ch.name + "'";
            }
            return false;
        }
        state.has_b = true;
    }
    return true;
}

bool VerifyChannelCompleteness(const std::unordered_map<std::string, ChannelPairState> &channels,
                               std::string *diagnostic)
{
    for (const auto &[name, state] : channels) {
        if (!state.has_a || !state.has_b) {
            if (diagnostic) {
                *diagnostic = "Channel '" + name + "' requires both endpoints 'a' and 'b'";
            }
            return false;
        }
    }
    return true;
}

bool ValidateDependenciesForService(const SessionServiceSpec &svc,
                                    const std::unordered_map<std::string, ServiceMeta> &meta_by_id,
                                    std::unordered_set<std::string_view> &seen_deps,
                                    std::string *diagnostic)
{
    seen_deps.clear();
    for (const auto &dep_id : svc.depends_on) {
        if (dep_id.empty()) {
            if (diagnostic) {
                *diagnostic = "Empty dependency id in service '" + svc.id + "'";
            }
            return false;
        }
        if (!seen_deps.insert(dep_id).second) {
            if (diagnostic) {
                *diagnostic = "Duplicate dependency '" + dep_id + "' in service '" + svc.id + "'";
            }
            return false;
        }

        const auto dep_it = meta_by_id.find(dep_id);
        if (dep_it == meta_by_id.end()) {
            if (diagnostic) {
                *diagnostic =
                    "Service '" + svc.id + "' depends on unknown or disabled '" + dep_id + "'";
            }
            return false;
        }

        const ServiceMeta &dep = dep_it->second;
        if (static_cast<std::uint8_t>(dep.tier) >= static_cast<std::uint8_t>(svc.tier)) {
            if (diagnostic) {
                *diagnostic = "Service '" + svc.id + "' (tier '" +
                              std::string(ServiceTierName(svc.tier)) +
                              "') can only depend on a lower tier; '" + dep_id + "' is in tier '" +
                              std::string(ServiceTierName(dep.tier)) + "'";
            }
            return false;
        }

        if (svc.role == ServiceRole::Critical && dep.optional) {
            if (diagnostic) {
                *diagnostic = "Critical service '" + svc.id +
                              "' cannot depend on optional service '" + dep_id + "'";
            }
            return false;
        }
    }

    return true;
}

bool ParseAndRegisterManifest(const std::filesystem::path &path, const SessionVariables &vars,
                              const std::map<std::string, std::filesystem::path> &exec_overrides,
                              ManifestLoadState &state, std::string *diagnostic)
{
    std::ifstream input(path);
    if (!input) {
        if (diagnostic) {
            *diagnostic = "Cannot open session service manifest: " + path.string();
        }
        return false;
    }

    const auto parsed = nlohmann::json::parse(input, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
        if (diagnostic) {
            *diagnostic = "Invalid JSON in session service manifest: " + path.string();
        }
        return false;
    }

    SessionServiceDto dto;
    try {
        dto = parsed.get<SessionServiceDto>();
    } catch (const std::exception &error) {
        if (diagnostic) {
            *diagnostic =
                "Malformed manifest '" + path.string() + "': " + std::string(error.what());
        }
        return false;
    }

    if (!dto.enabled) {
        return true;
    }

    if (dto.id.empty() || dto.executable.empty()) {
        if (diagnostic) {
            *diagnostic = "Manifest '" + path.string() + "' missing non-empty id or executable";
        }
        return false;
    }

    const auto tier = ParseServiceTier(dto.tier);
    if (!tier) {
        if (diagnostic) {
            *diagnostic = "Unsupported tier '" + dto.tier + "' in manifest '" + path.string() + "'";
        }
        return false;
    }

    const auto role = ParseServiceRole(dto.role);
    if (!role) {
        if (diagnostic) {
            *diagnostic = "Unsupported role '" + dto.role + "' in manifest '" + path.string() + "'";
        }
        return false;
    }

    const auto readiness = ParseReadinessMode(dto.readiness);
    if (!readiness) {
        if (diagnostic) {
            *diagnostic = "Unsupported readiness mode '" + dto.readiness + "' in manifest '" +
                          path.string() + "'";
        }
        return false;
    }

    if (dto.ready_timeout_ms < kMinReadyTimeoutMs || dto.ready_timeout_ms > kMaxReadyTimeoutMs) {
        if (diagnostic) {
            *diagnostic = "Invalid ready_timeout_ms in manifest '" + path.string() + "'";
        }
        return false;
    }

    if (!state.meta_by_id.emplace(dto.id, ServiceMeta{*tier, dto.optional}).second) {
        if (diagnostic) {
            *diagnostic = "Duplicate session service id '" + dto.id + "'";
        }
        return false;
    }

    SessionServiceSpec spec;
    spec.id = std::move(dto.id);
    spec.tier = *tier;
    spec.role = *role;
    spec.optional = dto.optional;
    spec.readiness = *readiness;
    spec.ready_timeout_ms = dto.ready_timeout_ms;
    spec.depends_on = std::move(dto.depends_on);

    const auto override_it = exec_overrides.find(spec.id);
    if (override_it != exec_overrides.end()) {
        spec.executable = override_it->second;
    } else {
        spec.executable = ExpandVariables(dto.executable, vars);
    }

    spec.args.reserve(dto.args.size());
    for (const auto &arg : dto.args) {
        spec.args.push_back(ExpandVariables(arg, vars));
    }

    if (dto.has_channel) {
        if (dto.optional) {
            if (diagnostic) {
                *diagnostic = "Optional service '" + spec.id + "' cannot own a paired IPC channel";
            }
            return false;
        }
        const auto endpoint = ParseChannelEndpoint(dto.channel.endpoint);
        if (dto.channel.name.empty() || !endpoint || dto.channel.target_fd < 3) {
            if (diagnostic) {
                *diagnostic = "Invalid channel binding in manifest '" + path.string() + "'";
            }
            return false;
        }
        spec.channel = ChannelBinding{dto.channel.name, *endpoint, dto.channel.target_fd};
        if (!RegisterChannelEndpoint(*spec.channel, state.channels, diagnostic)) {
            return false;
        }
    }

    state.tier_buckets[static_cast<std::size_t>(spec.tier)].push_back(std::move(spec));
    ++state.total_count;
    return true;
}

} // namespace

std::optional<ServiceTier> ParseServiceTier(std::string_view raw) noexcept
{
    return LookupEnum(kTierTable, raw);
}

std::string_view ServiceTierName(ServiceTier tier) noexcept
{
    const auto index = static_cast<std::size_t>(tier);
    return (index < kTierTable.size()) ? kTierTable[index].name : kTierServices;
}

std::optional<ServiceRole> ParseServiceRole(std::string_view raw) noexcept
{
    return LookupEnum(kRoleTable, raw);
}

std::optional<ReadinessMode> ParseReadinessMode(std::string_view raw) noexcept
{
    return LookupEnum(kReadinessTable, raw);
}

std::optional<ChannelEndpoint> ParseChannelEndpoint(std::string_view raw) noexcept
{
    return LookupEnum(kEndpointTable, raw);
}

std::filesystem::path ResolveServicesDirectory(const std::filesystem::path &bin_dir,
                                               const std::filesystem::path &explicit_dir)
{
    if (!explicit_dir.empty()) {
        return explicit_dir;
    }

    if (const char *env_dir = std::getenv(kServicesEnvVar); env_dir && *env_dir != '\0') {
        return std::filesystem::path(env_dir);
    }

    return bin_dir.parent_path() / "share/prism/session/services.d";
}

bool LoadSessionServices(const std::filesystem::path &services_dir, const SessionVariables &vars,
                         const std::map<std::string, std::filesystem::path> &exec_overrides,
                         std::vector<SessionServiceSpec> &out_services, std::string *diagnostic)
{
    out_services.clear();

    std::error_code ec;
    if (!std::filesystem::is_directory(services_dir, ec)) {
        if (diagnostic) {
            *diagnostic = "Session services directory not found: " + services_dir.string();
        }
        return false;
    }

    std::vector<std::filesystem::path> manifest_files;
    for (const auto &entry : std::filesystem::directory_iterator(services_dir, ec)) {
        if (ec) {
            break;
        }
        if (!entry.is_regular_file(ec)) {
            continue;
        }
        if (entry.path().extension().string() == kJsonExt) {
            manifest_files.push_back(entry.path());
        }
    }

    std::sort(manifest_files.begin(), manifest_files.end());
    if (manifest_files.empty()) {
        if (diagnostic) {
            *diagnostic = "No session service manifests (*.json) found in " + services_dir.string();
        }
        return false;
    }

    ManifestLoadState state;
    state.meta_by_id.reserve(manifest_files.size());
    for (const auto &path : manifest_files) {
        if (!ParseAndRegisterManifest(path, vars, exec_overrides, state, diagnostic)) {
            return false;
        }
    }

    if (state.total_count == 0U) {
        if (diagnostic) {
            *diagnostic =
                "All session service manifests in " + services_dir.string() + " are disabled";
        }
        return false;
    }

    if (!VerifyChannelCompleteness(state.channels, diagnostic)) {
        return false;
    }

    out_services.reserve(state.total_count);
    std::unordered_set<std::string_view> seen_deps;
    for (auto &bucket : state.tier_buckets) {
        for (auto &spec : bucket) {
            if (!ValidateDependenciesForService(spec, state.meta_by_id, seen_deps, diagnostic)) {
                out_services.clear();
                return false;
            }
            out_services.push_back(std::move(spec));
        }
    }

    return true;
}

} // namespace prism::session
