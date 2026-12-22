#pragma once

#include "prism/protocols/common.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace prism::proto::notify {

inline constexpr std::string_view kServiceName = "prism.notify";
inline constexpr svc::ServiceId kServiceId = svc::ServiceIdFromName(kServiceName);

enum class Method : std::uint32_t {
    Send = 1,
    Close = 2,
    RegisterProvider = 3,
    ReportEvent = 4,
};

enum class Topic : std::uint32_t {
    Requests = 1,
    Events = 2,
};

enum class Scope : std::uint8_t {
    Window = 0,
    Desktop = 1,
};

enum class Tone : std::uint8_t {
    Info = 0,
    Success = 1,
    Warning = 2,
    Error = 3,
};

enum class CloseReason : std::uint8_t {
    Expired = 0,
    Dismissed = 1,
    ActionInvoked = 2,
    Replaced = 3,
    ClosedByCaller = 4,
    ParentClosed = 5,
};

struct NotifyAction {
    std::string id;
    std::string label;
    bool is_primary{false};
};

struct SendReply {
    std::uint64_t notification_id{0};
};

struct Send {
    static constexpr std::string_view kServiceName = notify::kServiceName;
    static constexpr svc::ServiceId kServiceId = notify::kServiceId;
    static constexpr std::string_view kMethodName = "notify.send";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::Send);
    using Reply = SendReply;

    std::uint8_t scope{static_cast<std::uint8_t>(Scope::Window)};
    std::uint8_t tone{static_cast<std::uint8_t>(Tone::Info)};
    std::string parent_window;
    std::string icon;
    std::string title;
    std::string message;
    std::uint32_t timeout_ms{4000};
    std::vector<NotifyAction> actions;
    std::string replace_key;
};

struct CloseReply {
    bool closed{false};
};

struct Close {
    static constexpr std::string_view kServiceName = notify::kServiceName;
    static constexpr svc::ServiceId kServiceId = notify::kServiceId;
    static constexpr std::string_view kMethodName = "notify.close";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::Close);
    using Reply = CloseReply;

    std::uint64_t notification_id{0};
};

struct RegisterProviderReply {
    bool registered{false};
};

struct RegisterProvider {
    static constexpr std::string_view kServiceName = notify::kServiceName;
    static constexpr svc::ServiceId kServiceId = notify::kServiceId;
    static constexpr std::string_view kMethodName = "notify.register_provider";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::RegisterProvider);
    using Reply = RegisterProviderReply;

    std::string provider_name;
    std::string version;
};

struct ReportEventReply {
    bool recorded{false};
};

struct ReportEvent {
    static constexpr std::string_view kServiceName = notify::kServiceName;
    static constexpr svc::ServiceId kServiceId = notify::kServiceId;
    static constexpr std::string_view kMethodName = "notify.report_event";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::ReportEvent);
    using Reply = ReportEventReply;

    std::uint64_t notification_id{0};
    std::string kind; // "action" | "closed"
    std::string action_id;
    std::uint8_t close_reason{static_cast<std::uint8_t>(CloseReason::Dismissed)};
};

struct DispatchEvent {
    std::string kind; // "send" | "close"
    std::uint64_t notification_id{0};
    std::string caller_app_id;
    Send request;
};

struct WatchRequests {
    static constexpr std::string_view kServiceName = notify::kServiceName;
    static constexpr svc::ServiceId kServiceId = notify::kServiceId;
    static constexpr std::string_view kTopicName = "notify.requests";
    static constexpr std::uint32_t kTopicId = static_cast<std::uint32_t>(Topic::Requests);
    using Event = DispatchEvent;
};

struct ClientEvent {
    std::string kind; // "action" | "closed"
    std::uint64_t notification_id{0};
    std::string action_id;
    std::uint8_t close_reason{static_cast<std::uint8_t>(CloseReason::Dismissed)};
};

struct WatchEvents {
    static constexpr std::string_view kServiceName = notify::kServiceName;
    static constexpr svc::ServiceId kServiceId = notify::kServiceId;
    static constexpr std::string_view kTopicName = "notify.events";
    static constexpr std::uint32_t kTopicId = static_cast<std::uint32_t>(Topic::Events);
    using Event = ClientEvent;
};

inline void to_json(nlohmann::json &j, const WatchRequests &)
{
    j = nlohmann::json::object();
}

inline void from_json(const nlohmann::json &, WatchRequests &)
{
}

inline void to_json(nlohmann::json &j, const WatchEvents &)
{
    j = nlohmann::json::object();
}

inline void from_json(const nlohmann::json &, WatchEvents &)
{
}

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(NotifyAction, id, label, is_primary)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SendReply, notification_id)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Send, scope, tone, parent_window, icon, title,
                                                message, timeout_ms, actions, replace_key)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(CloseReply, closed)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Close, notification_id)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(RegisterProviderReply, registered)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(RegisterProvider, provider_name, version)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ReportEventReply, recorded)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ReportEvent, notification_id, kind, action_id,
                                                close_reason)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(DispatchEvent, kind, notification_id, caller_app_id,
                                                request)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ClientEvent, kind, notification_id, action_id,
                                                close_reason)

} // namespace prism::proto::notify
