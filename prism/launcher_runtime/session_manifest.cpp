#include "session_manifest_p.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <nlohmann/json.hpp>
#include <set>
#include <utility>

namespace prism::session {

namespace {

constexpr const char *kServicesEnvVar = "PRISM_SESSION_SERVICES_DIR";
constexpr std::string_view kJsonExt = ".json";

struct ChannelBindingDto {
    std::string name;
    std::string endpoint;
    int target_fd{-1};
};

struct SessionServiceDto {
    std::string id;
    std::string executable;
    std::string role;
    bool optional{false};
    bool enabled{true};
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
    j.at("executable").get_to(dto.executable);
    j.at("role").get_to(dto.role);
    if (j.contains("optional")) {
        j.at("optional").get_to(dto.optional);
    }
    if (j.contains("enabled")) {
        j.at("enabled").get_to(dto.enabled);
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

bool ValidateChannelPairings(const std::vector<SessionServiceSpec> &services,
                             std::string *diagnostic)
{
    struct PairState {
        bool has_a{false};
        bool has_b{false};
    };

    std::map<std::string, PairState> channels;
    for (const auto &svc : services) {
        if (!svc.channel.has_value()) {
            continue;
        }

        const auto &ch = *svc.channel;
        PairState &state = channels[ch.name];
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
    }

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

} // namespace

std::optional<ServiceRole> ParseServiceRole(std::string_view raw) noexcept
{
    if (raw == kRoleCritical) {
        return ServiceRole::Critical;
    }
    if (raw == kRoleAuxiliary) {
        return ServiceRole::Auxiliary;
    }
    return std::nullopt;
}

std::optional<ChannelEndpoint> ParseChannelEndpoint(std::string_view raw) noexcept
{
    if (raw == kEndpointA) {
        return ChannelEndpoint::EndpointA;
    }
    if (raw == kEndpointB) {
        return ChannelEndpoint::EndpointB;
    }
    return std::nullopt;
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

    std::set<std::string> seen_ids;
    for (const auto &path : manifest_files) {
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
            continue;
        }

        if (dto.id.empty() || dto.executable.empty()) {
            if (diagnostic) {
                *diagnostic = "Manifest '" + path.string() + "' missing non-empty id or executable";
            }
            return false;
        }

        if (!seen_ids.insert(dto.id).second) {
            if (diagnostic) {
                *diagnostic = "Duplicate session service id '" + dto.id + "'";
            }
            return false;
        }

        const auto role = ParseServiceRole(dto.role);
        if (!role) {
            if (diagnostic) {
                *diagnostic =
                    "Unsupported role '" + dto.role + "' in manifest '" + path.string() + "'";
            }
            return false;
        }

        SessionServiceSpec spec;
        spec.id = std::move(dto.id);
        spec.role = *role;
        spec.optional = dto.optional;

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
                    *diagnostic =
                        "Optional service '" + spec.id + "' cannot own a paired IPC channel";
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
        }

        out_services.push_back(std::move(spec));
    }

    if (out_services.empty()) {
        if (diagnostic) {
            *diagnostic =
                "All session service manifests in " + services_dir.string() + " are disabled";
        }
        return false;
    }

    return ValidateChannelPairings(out_services, diagnostic);
}

} // namespace prism::session
