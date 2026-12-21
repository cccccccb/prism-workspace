#pragma once

#include "prism/protocols/common.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace prism::proto::settings {

inline constexpr std::string_view kServiceName = "prism.settings";
inline constexpr svc::ServiceId kServiceId = svc::ServiceIdFromName(kServiceName);

enum class Method : std::uint32_t {
    Get = 1,
    Set = 2,
    Remove = 3,
    ListPrefix = 4,
};

enum class Topic : std::uint32_t {
    Changed = 1,
};

struct Entry {
    std::string key;
    std::string value_json;
    std::uint64_t updated_ms{0};
};

struct GetReply {
    bool found{false};
    Entry entry;
};

struct Get {
    static constexpr std::string_view kServiceName = settings::kServiceName;
    static constexpr svc::ServiceId kServiceId = settings::kServiceId;
    static constexpr std::string_view kMethodName = "settings.get";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::Get);
    using Reply = GetReply;

    std::string key;
};

struct Set {
    static constexpr std::string_view kServiceName = settings::kServiceName;
    static constexpr svc::ServiceId kServiceId = settings::kServiceId;
    static constexpr std::string_view kMethodName = "settings.set";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::Set);
    using Reply = GetReply;

    std::string key;
    std::string value_json;
};

struct Remove {
    static constexpr std::string_view kServiceName = settings::kServiceName;
    static constexpr svc::ServiceId kServiceId = settings::kServiceId;
    static constexpr std::string_view kMethodName = "settings.remove";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::Remove);
    using Reply = GetReply;

    std::string key;
};

struct ListReply {
    std::vector<Entry> entries;
};

struct ListPrefix {
    static constexpr std::string_view kServiceName = settings::kServiceName;
    static constexpr svc::ServiceId kServiceId = settings::kServiceId;
    static constexpr std::string_view kMethodName = "settings.list_prefix";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::ListPrefix);
    using Reply = ListReply;

    std::string prefix;
    std::uint32_t limit{128};
};

struct ChangedEvent {
    std::string key;
    std::string value_json;
    bool removed{false};
    std::uint64_t updated_ms{0};
};

struct WatchChanged {
    static constexpr std::string_view kServiceName = settings::kServiceName;
    static constexpr svc::ServiceId kServiceId = settings::kServiceId;
    static constexpr std::string_view kTopicName = "settings.changed";
    static constexpr std::uint32_t kTopicId = static_cast<std::uint32_t>(Topic::Changed);
    using Event = ChangedEvent;

    std::string prefix;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Entry, key, value_json, updated_ms)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(GetReply, found, entry)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Get, key)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Set, key, value_json)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Remove, key)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ListReply, entries)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ListPrefix, prefix, limit)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ChangedEvent, key, value_json, removed, updated_ms)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(WatchChanged, prefix)

} // namespace prism::proto::settings
