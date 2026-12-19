#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prism::session {

inline constexpr std::string_view kRoleCritical = "critical";
inline constexpr std::string_view kRoleAuxiliary = "auxiliary";
inline constexpr std::string_view kEndpointA = "a";
inline constexpr std::string_view kEndpointB = "b";

enum class ServiceRole {
    Critical,
    Auxiliary,
};

enum class ChannelEndpoint {
    None,
    EndpointA,
    EndpointB,
};

struct ChannelBinding {
    std::string name;
    ChannelEndpoint endpoint{ChannelEndpoint::None};
    int target_fd{-1};
};

struct SessionServiceSpec {
    std::string id;
    std::filesystem::path executable;
    ServiceRole role{ServiceRole::Auxiliary};
    bool optional{false};
    std::optional<ChannelBinding> channel;
    std::vector<std::string> args;
};

struct SessionVariables {
    std::string bin_dir;
    std::string share_dir;
    std::string apps_root;
    std::string themes_root;
    std::string theme_id;
    std::string color_scheme;
    std::string scanout;
    std::string parent_pid;
    std::string wayland_display;
};

std::optional<ServiceRole> ParseServiceRole(std::string_view raw) noexcept;
std::optional<ChannelEndpoint> ParseChannelEndpoint(std::string_view raw) noexcept;

std::filesystem::path ResolveServicesDirectory(const std::filesystem::path &bin_dir,
                                               const std::filesystem::path &explicit_dir);

bool LoadSessionServices(const std::filesystem::path &services_dir, const SessionVariables &vars,
                         const std::map<std::string, std::filesystem::path> &exec_overrides,
                         std::vector<SessionServiceSpec> &out_services, std::string *diagnostic);

} // namespace prism::session
