#pragma once

#include "prism/protocols/common.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace prism::proto::net {

inline constexpr std::string_view kServiceName = "prism.net";
inline constexpr svc::ServiceId kServiceId = svc::ServiceIdFromName(kServiceName);

enum class Method : std::uint32_t {
    HttpRequest = 1,
    OpenSseStream = 2,
    WebSocketConnect = 3,
    GetNetworkState = 4,
};

enum class Topic : std::uint32_t {
    SseChunk = 1,
    NetworkStateChanged = 2,
};

struct HttpReply {
    std::uint32_t http_status{0};
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
};

struct HttpRequest {
    static constexpr std::string_view kServiceName = net::kServiceName;
    static constexpr svc::ServiceId kServiceId = net::kServiceId;
    static constexpr std::string_view kMethodName = "net.http_request";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::HttpRequest);
    using Reply = HttpReply;

    std::string method;
    std::string url;
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
    std::uint32_t timeout_ms{15000};
};

struct SseChunkEvent {
    std::string stream_id;
    std::string event_name;
    std::string data;
    bool done{false};
};

struct StateReply {
    bool online{false};
    std::string active_interface;
    std::string ipv4_address;
};

struct GetNetworkState {
    static constexpr std::string_view kServiceName = net::kServiceName;
    static constexpr svc::ServiceId kServiceId = net::kServiceId;
    static constexpr std::string_view kMethodName = "net.get_state";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::GetNetworkState);
    using Reply = StateReply;
};

inline void to_json(nlohmann::json &j, const GetNetworkState &)
{
    j = nlohmann::json::object();
}

inline void from_json(const nlohmann::json &, GetNetworkState &)
{
}

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(HttpReply, http_status, headers, body)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(HttpRequest, method, url, headers, body, timeout_ms)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SseChunkEvent, stream_id, event_name, data, done)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(StateReply, online, active_interface, ipv4_address)

} // namespace prism::proto::net
