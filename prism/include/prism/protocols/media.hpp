#pragma once

#include "prism/protocols/common.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace prism::proto::media {

inline constexpr std::string_view kServiceName = "prism.media";
inline constexpr svc::ServiceId kServiceId = svc::ServiceIdFromName(kServiceName);

enum class Method : std::uint32_t {
    Open = 1,
    Play = 2,
    Pause = 3,
    Seek = 4,
    Stop = 5,
    SetRate = 6,
    Probe = 7,
    ExtractThumbnail = 8,
};

enum class Topic : std::uint32_t {
    PlaybackState = 1,
    SurfaceReady = 2,
};

enum class VideoFitMode : std::uint8_t {
    Contain = 0,
    Cover = 1,
    Fill = 2,
};

struct VideoSurfaceSpec {
    std::string stream_id;
    std::uint32_t width{0};
    std::uint32_t height{0};
    std::uint32_t drm_fourcc{0};
    std::uint8_t fit_mode{static_cast<std::uint8_t>(VideoFitMode::Contain)};
    bool zero_copy_dmabuf{false};
};

struct PlaybackState {
    std::string stream_id;
    bool playing{false};
    double position_sec{0.0};
    double duration_sec{0.0};
    double playback_rate{1.0};
    VideoSurfaceSpec surface;
};

struct Open {
    static constexpr std::string_view kServiceName = media::kServiceName;
    static constexpr svc::ServiceId kServiceId = media::kServiceId;
    static constexpr std::string_view kMethodName = "media.open";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::Open);
    using Reply = PlaybackState;

    std::string source_uri;
    bool use_attached_fd{false};
    bool hardware_decode{true};
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(VideoSurfaceSpec, stream_id, width, height,
                                                drm_fourcc, fit_mode, zero_copy_dmabuf)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(PlaybackState, stream_id, playing, position_sec,
                                                duration_sec, playback_rate, surface)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Open, source_uri, use_attached_fd, hardware_decode)

} // namespace prism::proto::media
