#pragma once

#include "prism/protocols/common.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace prism::proto::dialog {

inline constexpr std::string_view kServiceName = "prism.dialog";
inline constexpr svc::ServiceId kServiceId = svc::ServiceIdFromName(kServiceName);

enum class Method : std::uint32_t {
    Show = 1,
    Cancel = 2,
    RegisterProvider = 3,
    Complete = 4,
};

enum class Topic : std::uint32_t {
    Requests = 1,
};

enum class Tone : std::uint8_t {
    Neutral = 0,
    Info = 1,
    Warning = 2,
    Danger = 3,
};

enum class FieldKind : std::uint8_t {
    Text = 0,
    Password = 1,
    Checkbox = 2,
};

enum class ActionRole : std::uint8_t {
    Secondary = 0,
    Primary = 1,
    Destructive = 2,
};

struct DialogField {
    std::string id;
    std::string label;
    std::uint8_t kind{static_cast<std::uint8_t>(FieldKind::Text)};
    std::string placeholder;
    std::string initial_value;
    bool required{false};
    bool checked{false};
};

struct DialogAction {
    std::string id;
    std::string label;
    std::uint8_t role{static_cast<std::uint8_t>(ActionRole::Secondary)};
    bool is_default{false};
    bool is_cancel{false};
};

struct ShowReply {
    bool dismissed{true};
    std::string action_id;
    std::unordered_map<std::string, std::string> field_values;
    std::unordered_map<std::string, bool> checkbox_values;
};

struct Show {
    static constexpr std::string_view kServiceName = dialog::kServiceName;
    static constexpr svc::ServiceId kServiceId = dialog::kServiceId;
    static constexpr std::string_view kMethodName = "dialog.show";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::Show);
    using Reply = ShowReply;

    std::string parent_window;
    std::uint8_t tone{static_cast<std::uint8_t>(Tone::Neutral)};
    std::string icon;
    std::string title;
    std::string message;
    std::string detail;
    std::vector<DialogField> fields;
    std::vector<DialogAction> actions;
    bool dismiss_on_escape{true};
};

struct CancelReply {
    bool cancelled{false};
};

struct Cancel {
    static constexpr std::string_view kServiceName = dialog::kServiceName;
    static constexpr svc::ServiceId kServiceId = dialog::kServiceId;
    static constexpr std::string_view kMethodName = "dialog.cancel";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::Cancel);
    using Reply = CancelReply;

    std::uint64_t request_id{0};
};

struct RegisterProviderReply {
    bool registered{false};
};

struct RegisterProvider {
    static constexpr std::string_view kServiceName = dialog::kServiceName;
    static constexpr svc::ServiceId kServiceId = dialog::kServiceId;
    static constexpr std::string_view kMethodName = "dialog.register_provider";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::RegisterProvider);
    using Reply = RegisterProviderReply;

    std::string provider_name;
    std::string version;
};

struct DispatchEvent {
    std::string kind; // "show" | "cancel"
    std::uint64_t dispatch_id{0};
    std::string caller_app_id;
    Show request;
};

struct WatchRequests {
    static constexpr std::string_view kServiceName = dialog::kServiceName;
    static constexpr svc::ServiceId kServiceId = dialog::kServiceId;
    static constexpr std::string_view kTopicName = "dialog.requests";
    static constexpr std::uint32_t kTopicId = static_cast<std::uint32_t>(Topic::Requests);
    using Event = DispatchEvent;
};

struct CompleteReply {
    bool recorded{false};
};

struct Complete {
    static constexpr std::string_view kServiceName = dialog::kServiceName;
    static constexpr svc::ServiceId kServiceId = dialog::kServiceId;
    static constexpr std::string_view kMethodName = "dialog.complete";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::Complete);
    using Reply = CompleteReply;

    std::uint64_t dispatch_id{0};
    bool dismissed{true};
    std::string action_id;
    std::unordered_map<std::string, std::string> field_values;
    std::unordered_map<std::string, bool> checkbox_values;
};

inline void to_json(nlohmann::json &j, const WatchRequests &)
{
    j = nlohmann::json::object();
}

inline void from_json(const nlohmann::json &, WatchRequests &)
{
}

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(DialogField, id, label, kind, placeholder,
                                                initial_value, required, checked)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(DialogAction, id, label, role, is_default,
                                                is_cancel)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ShowReply, dismissed, action_id, field_values,
                                                checkbox_values)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Show, parent_window, tone, icon, title, message,
                                                detail, fields, actions, dismiss_on_escape)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(CancelReply, cancelled)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Cancel, request_id)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(RegisterProviderReply, registered)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(RegisterProvider, provider_name, version)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(DispatchEvent, kind, dispatch_id, caller_app_id,
                                                request)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(CompleteReply, recorded)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Complete, dispatch_id, dismissed, action_id,
                                                field_values, checkbox_values)

} // namespace prism::proto::dialog
