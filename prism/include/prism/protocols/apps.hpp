#pragma once

#include "prism/protocols/common.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace prism::proto::apps {

inline constexpr std::string_view kServiceName = "prism.apps";
inline constexpr svc::ServiceId kServiceId = svc::ServiceIdFromName(kServiceName);

enum class Method : std::uint32_t {
    ListInstalled = 1,
    Launch = 2,
};

struct InstalledApp {
    std::string app_id;
    std::string name;
    std::string version;
    bool has_lumen_ui{false};
    std::vector<std::string> capabilities;
};

struct ListInstalledReply {
    std::vector<InstalledApp> apps;
};

struct ListInstalled {
    static constexpr std::string_view kServiceName = apps::kServiceName;
    static constexpr svc::ServiceId kServiceId = apps::kServiceId;
    static constexpr std::string_view kMethodName = "apps.list_installed";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::ListInstalled);
    using Reply = ListInstalledReply;
};

struct LaunchReply {
    bool queued{false};
    std::uint64_t launch_request_id{0};
};

struct Launch {
    static constexpr std::string_view kServiceName = apps::kServiceName;
    static constexpr svc::ServiceId kServiceId = apps::kServiceId;
    static constexpr std::string_view kMethodName = "apps.launch";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::Launch);
    using Reply = LaunchReply;

    std::string app_id;
};

inline void to_json(nlohmann::json &j, const ListInstalled &)
{
    j = nlohmann::json::object();
}

inline void from_json(const nlohmann::json &, ListInstalled &)
{
}

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(InstalledApp, app_id, name, version, has_lumen_ui,
                                                capabilities)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ListInstalledReply, apps)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(LaunchReply, queued, launch_request_id)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Launch, app_id)

} // namespace prism::proto::apps
