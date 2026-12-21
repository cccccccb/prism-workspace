#pragma once

#include "prism/protocols/common.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace prism::proto::file_chooser {

inline constexpr std::string_view kServiceName = "prism.file_chooser";
inline constexpr svc::ServiceId kServiceId = svc::ServiceIdFromName(kServiceName);

enum class Method : std::uint32_t {
    Open = 1,
    Cancel = 2,
    RegisterProvider = 3,
    Complete = 4,
};

enum class Topic : std::uint32_t {
    Requests = 1,
};

enum class Mode : std::uint8_t {
    OpenFile = 0,
    OpenFiles = 1,
    SaveFile = 2,
    SelectFolder = 3,
};

struct FileFilter {
    std::string label;
    std::vector<std::string> globs;
    std::vector<std::string> mime_types;
};

struct GrantedFileItem {
    std::string grant_id;
    std::string display_name;
    std::string mime_type;
    std::uint64_t size_bytes{0};
    std::uint64_t mtime_ms{0};
    bool is_directory{false};
    bool writable{false};
};

struct OpenReply {
    bool accepted{false};
    std::vector<GrantedFileItem> items;
};

struct Open {
    static constexpr std::string_view kServiceName = file_chooser::kServiceName;
    static constexpr svc::ServiceId kServiceId = file_chooser::kServiceId;
    static constexpr std::string_view kMethodName = "file_chooser.open";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::Open);
    using Reply = OpenReply;

    std::uint8_t mode{static_cast<std::uint8_t>(Mode::OpenFile)};
    std::string title;
    std::string accept_label;
    std::string parent_window;
    std::string suggested_name;
    std::string initial_dir_token;
    std::vector<FileFilter> filters;
    std::uint32_t max_items{32};
    bool request_write{false};
};

struct CancelReply {
    bool cancelled{false};
};

struct Cancel {
    static constexpr std::string_view kServiceName = file_chooser::kServiceName;
    static constexpr svc::ServiceId kServiceId = file_chooser::kServiceId;
    static constexpr std::string_view kMethodName = "file_chooser.cancel";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::Cancel);
    using Reply = CancelReply;

    std::uint64_t request_id{0};
};

struct RegisterProviderReply {
    bool registered{false};
};

struct RegisterProvider {
    static constexpr std::string_view kServiceName = file_chooser::kServiceName;
    static constexpr svc::ServiceId kServiceId = file_chooser::kServiceId;
    static constexpr std::string_view kMethodName = "file_chooser.register_provider";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::RegisterProvider);
    using Reply = RegisterProviderReply;

    std::string provider_name;
    std::string version;
};

struct DispatchEvent {
    std::string kind; // "open" | "cancel"
    std::uint64_t dispatch_id{0};
    std::string caller_app_id;
    std::string resolved_initial_dir;
    Open request;
};

struct WatchRequests {
    static constexpr std::string_view kServiceName = file_chooser::kServiceName;
    static constexpr svc::ServiceId kServiceId = file_chooser::kServiceId;
    static constexpr std::string_view kTopicName = "file_chooser.requests";
    static constexpr std::uint32_t kTopicId = static_cast<std::uint32_t>(Topic::Requests);
    using Event = DispatchEvent;
};

struct CompleteReply {
    bool recorded{false};
};

struct Complete {
    static constexpr std::string_view kServiceName = file_chooser::kServiceName;
    static constexpr svc::ServiceId kServiceId = file_chooser::kServiceId;
    static constexpr std::string_view kMethodName = "file_chooser.complete";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::Complete);
    using Reply = CompleteReply;

    std::uint64_t dispatch_id{0};
    bool accepted{false};
    std::vector<std::string> selected_paths;
};

inline void to_json(nlohmann::json &j, const WatchRequests &)
{
    j = nlohmann::json::object();
}

inline void from_json(const nlohmann::json &, WatchRequests &)
{
}

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FileFilter, label, globs, mime_types)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(GrantedFileItem, grant_id, display_name, mime_type,
                                                size_bytes, mtime_ms, is_directory, writable)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(OpenReply, accepted, items)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Open, mode, title, accept_label, parent_window,
                                                suggested_name, initial_dir_token, filters,
                                                max_items, request_write)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(CancelReply, cancelled)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Cancel, request_id)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(RegisterProviderReply, registered)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(RegisterProvider, provider_name, version)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(DispatchEvent, kind, dispatch_id, caller_app_id,
                                                resolved_initial_dir, request)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(CompleteReply, recorded)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Complete, dispatch_id, accepted, selected_paths)

} // namespace prism::proto::file_chooser
