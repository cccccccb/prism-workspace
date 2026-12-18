#include "prism/svc/service_module.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

namespace prism::svc {

namespace {

#define PRISM_APP_MANIFEST_FILENAME "manifest.json"
#define PRISM_STAGE_2_5_UNAVAILABLE_MSG                                                            \
    "Contract frozen in Stage 2.3.5; runtime engine scheduled for Stage 2.5"

struct ManifestSummaryDto {
    std::string app_id;
    std::string name;
    std::string version;
    std::vector<std::string> capabilities;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ManifestSummaryDto, app_id, name, version,
                                                capabilities)

static bool TryParseManifest(const std::filesystem::path &manifest_path, InstalledAppDto &out)
{
    std::ifstream in(manifest_path);
    if (!in.is_open()) {
        return false;
    }

    const auto parsed = nlohmann::json::parse(in, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
        return false;
    }

    try {
        const auto summary = parsed.get<ManifestSummaryDto>();
        if (summary.app_id.empty()) {
            return false;
        }

        out.app_id = summary.app_id;
        out.name = summary.name.empty() ? summary.app_id : summary.name;
        out.version = summary.version;
        out.has_lumen_ui = parsed.contains("ui");
        out.capabilities = summary.capabilities;
        return true;
    } catch (...) {
        return false;
    }
}

constexpr std::array<MethodDescriptor, 2> kAppsMethods = {{
    {static_cast<std::uint32_t>(AppsMethod::ListInstalled), "apps.list_installed",
     PRISM_SVC_CAP_APPS_READ, RiskLevel::Low, CallMode::Unary, "{}", "{\"apps\":[]}",
     "Enumerate installed Prism applications from configured package roots"},
    {static_cast<std::uint32_t>(AppsMethod::Launch), "apps.launch", PRISM_SVC_CAP_APPS_LAUNCH,
     RiskLevel::Medium, CallMode::Unary, "{\"app_id\":\"string\"}",
     "{\"queued\":\"bool\",\"launch_request_id\":\"uint64\"}",
     "Request prism-launcher to launch or focus an application"},
}};

constexpr std::array<MethodDescriptor, 6> kNetMethods = {{
    {static_cast<std::uint32_t>(NetMethod::HttpRequest), "net.http_request", PRISM_SVC_CAP_NET_HTTP,
     RiskLevel::Medium, CallMode::Unary, "{\"method\":\"string\",\"url\":\"string\"}",
     "{\"http_status\":\"uint32\",\"body\":\"string\"}",
     "Brokered async HTTP/HTTPS request via prismd curl_multi engine"},
    {static_cast<std::uint32_t>(NetMethod::OpenSseStream), "net.open_sse_stream",
     PRISM_SVC_CAP_NET_HTTP, RiskLevel::Medium, CallMode::ServerStream, "{\"url\":\"string\"}",
     "{\"stream_id\":\"string\"}",
     "Open streaming Server-Sent Events channel for AI model streaming and live feeds"},
    {static_cast<std::uint32_t>(NetMethod::WebSocketConnect), "net.ws_connect",
     PRISM_SVC_CAP_NET_HTTP, RiskLevel::Medium, CallMode::ServerStream, "{\"url\":\"string\"}",
     "{\"stream_id\":\"string\"}", "Establish full-duplex WebSocket connection"},
    {static_cast<std::uint32_t>(NetMethod::GetNetworkState), "net.get_state",
     PRISM_SVC_CAP_SYSTEM_INFO, RiskLevel::Low, CallMode::Unary, "{}",
     "{\"online\":\"bool\",\"active_interface\":\"string\"}",
     "Query host network online state via netlink"},
    {static_cast<std::uint32_t>(NetTopic::SseChunk), "net.sse_chunk", PRISM_SVC_CAP_NET_HTTP,
     RiskLevel::Low, CallMode::EventTopic, "{\"stream_id\":\"string\"}",
     "{\"data\":\"string\",\"done\":\"bool\"}", "Streaming SSE chunk notifications"},
    {static_cast<std::uint32_t>(NetTopic::NetworkStateChanged), "net.state_changed",
     PRISM_SVC_CAP_SYSTEM_INFO, RiskLevel::Low, CallMode::EventTopic, "{}", "{\"online\":\"bool\"}",
     "Network connectivity change notifications"},
}};

constexpr std::array<MethodDescriptor, 4> kAudioMethods = {{
    {static_cast<std::uint32_t>(AudioMethod::GetState), "audio.get_state",
     PRISM_SVC_CAP_AUDIO_CONTROL, RiskLevel::Low, CallMode::Unary, "{}",
     "{\"volume\":\"number\",\"muted\":\"bool\"}", "Query active audio volume and route"},
    {static_cast<std::uint32_t>(AudioMethod::SetVolume), "audio.set_volume",
     PRISM_SVC_CAP_AUDIO_CONTROL, RiskLevel::Low, CallMode::Unary, "{\"volume\":\"number\"}",
     "{\"volume\":\"number\"}", "Adjust master or active stream output volume"},
    {static_cast<std::uint32_t>(AudioMethod::SetMute), "audio.set_mute",
     PRISM_SVC_CAP_AUDIO_CONTROL, RiskLevel::Low, CallMode::Unary, "{\"muted\":\"bool\"}",
     "{\"muted\":\"bool\"}", "Toggle audio mute state"},
    {static_cast<std::uint32_t>(AudioTopic::StateChanged), "audio.state_changed",
     PRISM_SVC_CAP_AUDIO_CONTROL, RiskLevel::Low, CallMode::EventTopic, "{}",
     "{\"volume\":\"number\",\"muted\":\"bool\"}", "Audio routing and volume change events"},
}};

constexpr std::array<MethodDescriptor, 6> kMediaMethods = {{
    {static_cast<std::uint32_t>(MediaMethod::Open), "media.open", PRISM_SVC_CAP_MEDIA_PLAYBACK,
     RiskLevel::Low, CallMode::Unary, "{\"source_uri\":\"string\",\"hardware_decode\":\"bool\"}",
     "{\"stream_id\":\"string\",\"surface\":{}}",
     "Open playback session in isolated prism-media-worker with V4L2/DMABUF zero-copy surface"},
    {static_cast<std::uint32_t>(MediaMethod::Play), "media.play", PRISM_SVC_CAP_MEDIA_PLAYBACK,
     RiskLevel::Low, CallMode::Unary, "{\"stream_id\":\"string\"}", "{}", "Start/resume playback"},
    {static_cast<std::uint32_t>(MediaMethod::Pause), "media.pause", PRISM_SVC_CAP_MEDIA_PLAYBACK,
     RiskLevel::Low, CallMode::Unary, "{\"stream_id\":\"string\"}", "{}", "Pause playback"},
    {static_cast<std::uint32_t>(MediaMethod::Seek), "media.seek", PRISM_SVC_CAP_MEDIA_PLAYBACK,
     RiskLevel::Low, CallMode::Unary, "{\"stream_id\":\"string\",\"position_sec\":\"number\"}",
     "{}", "Seek media stream"},
    {static_cast<std::uint32_t>(MediaTopic::PlaybackState), "media.playback_state",
     PRISM_SVC_CAP_MEDIA_PLAYBACK, RiskLevel::Low, CallMode::EventTopic,
     "{\"stream_id\":\"string\"}", "{\"position_sec\":\"number\",\"playing\":\"bool\"}",
     "Throttled (4-10 Hz) playback state and clock updates"},
    {static_cast<std::uint32_t>(MediaTopic::SurfaceReady), "media.surface_ready",
     PRISM_SVC_CAP_MEDIA_PLAYBACK, RiskLevel::Low, CallMode::EventTopic,
     "{\"stream_id\":\"string\"}", "{\"zero_copy_dmabuf\":\"bool\"}",
     "VideoSurface wl_subsurface / linux-dmabuf readiness notifications"},
}};

class AppsService final : public IServiceModule {
public:
    explicit AppsService(std::vector<std::filesystem::path> app_roots)
        : app_roots_(std::move(app_roots))
    {
    }

    ServiceDescriptor Descriptor() const noexcept override
    {
        return {ServiceId::Apps, ServiceName(ServiceId::Apps),
                "Installed Prism application catalog and launcher bridge", true, kAppsMethods};
    }

    void HandleCall(const ServiceCallContext &ctx) override
    {
        static constexpr std::array<std::pair<AppsMethod, MethodHandler>, 2> kHandlers = {{
            {AppsMethod::ListInstalled, &AppsService::HandleListInstalled},
            {AppsMethod::Launch, &AppsService::HandleLaunch},
        }};

        const auto method = static_cast<AppsMethod>(ctx.method_id);
        for (const auto &[key, handler] : kHandlers) {
            if (key == method) {
                (this->*handler)(ctx);
                return;
            }
        }

        ctx.ReplyError(Status::NotFound, "Unknown apps method");
    }

private:
    using MethodHandler = void (AppsService::*)(const ServiceCallContext &);

    void HandleListInstalled(const ServiceCallContext &ctx)
    {
        AppsListInstalledReplyDto reply;
        for (const auto &root : app_roots_) {
            std::error_code ec;
            if (!std::filesystem::is_directory(root, ec)) {
                continue;
            }

            for (const auto &entry : std::filesystem::directory_iterator(root, ec)) {
                if (!entry.is_directory(ec)) {
                    continue;
                }

                InstalledAppDto app;
                if (TryParseManifest(entry.path() / PRISM_APP_MANIFEST_FILENAME, app)) {
                    reply.apps.push_back(std::move(app));
                }
            }
        }

        std::sort(
            reply.apps.begin(), reply.apps.end(),
            [](const InstalledAppDto &a, const InstalledAppDto &b) { return a.app_id < b.app_id; });
        ctx.ReplyDto(reply);
    }

    void HandleLaunch(const ServiceCallContext &ctx)
    {
        AppsLaunchRequestDto req;
        if (!DecodeDto(ctx.payload, req) || req.app_id.empty()) {
            ctx.ReplyError(Status::InvalidArgument, "app_id is required");
            return;
        }

        ctx.ReplyError(Status::Unavailable,
                       "Direct daemon launch bridge delegates to prism-launcher session");
    }

    std::vector<std::filesystem::path> app_roots_;
};

} // namespace

std::unique_ptr<IServiceModule> CreateAppsService(std::vector<std::filesystem::path> app_roots)
{
    return std::make_unique<AppsService>(std::move(app_roots));
}

std::unique_ptr<IServiceModule> CreateNetStubService()
{
    return std::make_unique<StubServiceModule>(
        ServiceDescriptor{ServiceId::Net, ServiceName(ServiceId::Net),
                          "Brokered async HTTP/2, SSE streaming, WebSocket, and netlink state",
                          false, kNetMethods},
        PRISM_STAGE_2_5_UNAVAILABLE_MSG);
}

std::unique_ptr<IServiceModule> CreateAudioStubService()
{
    return std::make_unique<StubServiceModule>(
        ServiceDescriptor{ServiceId::Audio, ServiceName(ServiceId::Audio),
                          "PipeWire/ALSA audio routing, volume control, and PCM capture", false,
                          kAudioMethods},
        PRISM_STAGE_2_5_UNAVAILABLE_MSG);
}

std::unique_ptr<IServiceModule> CreateMediaStubService()
{
    return std::make_unique<StubServiceModule>(
        ServiceDescriptor{ServiceId::Media, ServiceName(ServiceId::Media),
                          "Isolated prism-media-worker (FFmpeg + V4L2/DMABUF VideoSurface)", false,
                          kMediaMethods},
        PRISM_STAGE_2_5_UNAVAILABLE_MSG);
}

} // namespace prism::svc
