#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prism::session {

inline constexpr std::string_view kTierCore = "core";
inline constexpr std::string_view kTierDesktop = "desktop";
inline constexpr std::string_view kTierServices = "services";

inline constexpr std::string_view kRoleCritical = "critical";
inline constexpr std::string_view kRoleAuxiliary = "auxiliary";

inline constexpr std::string_view kReadinessSpawn = "spawn";
inline constexpr std::string_view kReadinessNotify = "notify";

inline constexpr std::string_view kEndpointA = "a";
inline constexpr std::string_view kEndpointB = "b";

inline constexpr int kDefaultReadyTimeoutMs = 5000;
inline constexpr int kMinReadyTimeoutMs = 100;
inline constexpr int kMaxReadyTimeoutMs = 60000;

enum class ServiceTier : std::uint8_t {
    Core = 0,
    Desktop = 1,
    Services = 2,
};

inline constexpr std::array<ServiceTier, 3> kStartupTierOrder = {
    ServiceTier::Core,
    ServiceTier::Desktop,
    ServiceTier::Services,
};

enum class ServiceRole : std::uint8_t {
    Critical,
    Auxiliary,
};

enum class ReadinessMode : std::uint8_t {
    Spawn,
    Notify,
};

enum class ChannelEndpoint : std::uint8_t {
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
    ServiceTier tier{ServiceTier::Services};
    std::filesystem::path executable;
    ServiceRole role{ServiceRole::Auxiliary};
    bool optional{false};
    ReadinessMode readiness{ReadinessMode::Spawn};
    int ready_timeout_ms{kDefaultReadyTimeoutMs};
    std::vector<std::string> depends_on;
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

std::optional<ServiceTier> ParseServiceTier(std::string_view raw) noexcept;
std::string_view ServiceTierName(ServiceTier tier) noexcept;
std::optional<ServiceRole> ParseServiceRole(std::string_view raw) noexcept;
std::optional<ReadinessMode> ParseReadinessMode(std::string_view raw) noexcept;
std::optional<ChannelEndpoint> ParseChannelEndpoint(std::string_view raw) noexcept;

std::filesystem::path ResolveServicesDirectory(const std::filesystem::path &bin_dir,
                                               const std::filesystem::path &explicit_dir);

bool LoadSessionServices(const std::filesystem::path &services_dir, const SessionVariables &vars,
                         const std::map<std::string, std::filesystem::path> &exec_overrides,
                         std::vector<SessionServiceSpec> &out_services, std::string *diagnostic);

} // namespace prism::session
