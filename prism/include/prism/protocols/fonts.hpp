#pragma once

#include "prism/protocols/common.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace prism::proto::fonts {

inline constexpr std::string_view kServiceName = "prism.fonts";
inline constexpr svc::ServiceId kServiceId = svc::ServiceIdFromName(kServiceName);

enum class Method : std::uint32_t {
    GetDefaults = 1,
    ListFamilies = 2,
    Resolve = 3,
    Refresh = 4,
};

enum class Topic : std::uint32_t {
    Changed = 1,
};

struct DefaultsReply {
    std::string ui_family;
    std::string mono_family;
    std::string serif_family;
    std::vector<std::string> fallback_families;
    double scale{1.0};
    std::uint64_t generation{1};
};

struct GetDefaults {
    static constexpr std::string_view kServiceName = fonts::kServiceName;
    static constexpr svc::ServiceId kServiceId = fonts::kServiceId;
    static constexpr std::string_view kMethodName = "fonts.get_defaults";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::GetDefaults);
    using Reply = DefaultsReply;
};

struct FamilyInfo {
    std::string family;
    std::vector<std::uint16_t> weights;
    bool has_italic{false};
    bool monospace{false};
    bool cjk{false};
};

struct ListFamiliesReply {
    std::vector<FamilyInfo> families;
    std::uint64_t generation{1};
};

struct ListFamilies {
    static constexpr std::string_view kServiceName = fonts::kServiceName;
    static constexpr svc::ServiceId kServiceId = fonts::kServiceId;
    static constexpr std::string_view kMethodName = "fonts.list_families";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::ListFamilies);
    using Reply = ListFamiliesReply;
};

struct ResolveReply {
    std::string matched_family;
    std::string path;
    int face_index{0};
    std::uint16_t weight{400};
    std::uint8_t slant{0};
    bool monospace{false};
    bool user_owned{false};
};

struct Resolve {
    static constexpr std::string_view kServiceName = fonts::kServiceName;
    static constexpr svc::ServiceId kServiceId = fonts::kServiceId;
    static constexpr std::string_view kMethodName = "fonts.resolve";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::Resolve);
    using Reply = ResolveReply;

    std::string family;
    std::uint16_t weight{400};
    std::uint8_t slant{0};
    std::uint32_t codepoint{0};
};

struct RefreshReply {
    std::uint64_t generation{1};
    std::uint32_t family_count{0};
};

struct Refresh {
    static constexpr std::string_view kServiceName = fonts::kServiceName;
    static constexpr svc::ServiceId kServiceId = fonts::kServiceId;
    static constexpr std::string_view kMethodName = "fonts.refresh";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::Refresh);
    using Reply = RefreshReply;
};

struct ChangedEvent {
    std::uint64_t generation{1};
    std::string ui_family;
    std::string mono_family;
    std::string serif_family;
    double scale{1.0};
};

struct SubscribeChanged {
    static constexpr std::string_view kServiceName = fonts::kServiceName;
    static constexpr svc::ServiceId kServiceId = fonts::kServiceId;
    static constexpr std::string_view kTopicName = "fonts.changed";
    static constexpr std::uint32_t kTopicId = static_cast<std::uint32_t>(Topic::Changed);
    using Event = ChangedEvent;
};

inline void to_json(nlohmann::json &j, const GetDefaults &)
{
    j = nlohmann::json::object();
}

inline void from_json(const nlohmann::json &, GetDefaults &)
{
}

inline void to_json(nlohmann::json &j, const ListFamilies &)
{
    j = nlohmann::json::object();
}

inline void from_json(const nlohmann::json &, ListFamilies &)
{
}

inline void to_json(nlohmann::json &j, const Refresh &)
{
    j = nlohmann::json::object();
}

inline void from_json(const nlohmann::json &, Refresh &)
{
}

inline void to_json(nlohmann::json &j, const SubscribeChanged &)
{
    j = nlohmann::json::object();
}

inline void from_json(const nlohmann::json &, SubscribeChanged &)
{
}

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(DefaultsReply, ui_family, mono_family, serif_family,
                                                fallback_families, scale, generation)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FamilyInfo, family, weights, has_italic, monospace,
                                                cjk)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ListFamiliesReply, families, generation)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Resolve, family, weight, slant, codepoint)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ResolveReply, matched_family, path, face_index,
                                                weight, slant, monospace, user_owned)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(RefreshReply, generation, family_count)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ChangedEvent, generation, ui_family, mono_family,
                                                serif_family, scale)

} // namespace prism::proto::fonts
