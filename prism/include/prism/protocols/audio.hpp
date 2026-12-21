#pragma once

#include "prism/protocols/common.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace prism::proto::audio {

inline constexpr std::string_view kServiceName = "prism.audio";
inline constexpr svc::ServiceId kServiceId = svc::ServiceIdFromName(kServiceName);

enum class Method : std::uint32_t {
    GetState = 1,
    SetVolume = 2,
    SetMute = 3,
    ListDevices = 4,
    SelectDevice = 5,
    StartCapture = 6,
    StopCapture = 7,
};

enum class Topic : std::uint32_t {
    StateChanged = 1,
};

struct State {
    double volume{1.0};
    bool muted{false};
    std::string active_device_id{};
};

struct GetState {
    static constexpr std::string_view kServiceName = audio::kServiceName;
    static constexpr svc::ServiceId kServiceId = audio::kServiceId;
    static constexpr std::string_view kMethodName = "audio.get_state";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::GetState);
    using Reply = State;
};

struct SetVolume {
    static constexpr std::string_view kServiceName = audio::kServiceName;
    static constexpr svc::ServiceId kServiceId = audio::kServiceId;
    static constexpr std::string_view kMethodName = "audio.set_volume";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::SetVolume);
    using Reply = State;

    double volume{1.0};
    bool muted{false};
    std::string active_device_id{};
};

inline void to_json(nlohmann::json &j, const GetState &)
{
    j = nlohmann::json::object();
}

inline void from_json(const nlohmann::json &, GetState &)
{
}

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(State, volume, muted, active_device_id)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SetVolume, volume, muted, active_device_id)

} // namespace prism::proto::audio
