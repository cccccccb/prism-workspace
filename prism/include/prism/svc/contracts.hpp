#pragma once

#include "prism/svc/protocol.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace prism::svc {

// ---------------------------------------------------------------------------
// Generic typed JSON DTO codec helpers (no raw string concatenation).
// ---------------------------------------------------------------------------

template <typename Dto> std::vector<std::uint8_t> EncodeDto(const Dto &dto)
{
    const std::string dumped = nlohmann::json(dto).dump();
    return std::vector<std::uint8_t>(dumped.begin(), dumped.end());
}

template <typename Dto> bool DecodeDto(std::span<const std::uint8_t> bytes, Dto &out)
{
    if (bytes.empty()) {
        out = Dto{};
        return true;
    }

    const auto parsed = nlohmann::json::parse(bytes.begin(), bytes.end(), nullptr, false);
    if (parsed.is_discarded()) {
        return false;
    }

    try {
        out = parsed.get<Dto>();
        return true;
    } catch (...) {
        return false;
    }
}

struct ErrorDetailDto {
    std::string message;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ErrorDetailDto, message)

// ---------------------------------------------------------------------------
// 1. prism.broker
// ---------------------------------------------------------------------------

enum class BrokerMethod : std::uint32_t {
    ListServices = 1,
    DescribeService = 2,
    GetAuditLog = 3,
    RegisterClientContext = 4,
    RegisterWorkerIdentity = 5,
    RevokeWorkerIdentity = 6,
};

struct BrokerServiceSummaryDto {
    std::uint32_t service_id{0};
    std::string name;
    std::string summary;
    bool implemented{true};
    std::uint32_t method_count{0};
};

struct BrokerListServicesReplyDto {
    std::vector<BrokerServiceSummaryDto> services;
};

struct BrokerDescribeRequestDto {
    std::uint32_t service_id{0};
};

struct BrokerMethodSchemaDto {
    std::uint32_t method_id{0};
    std::string name;
    std::string capability;
    std::string risk;
    std::string mode;
    std::string input_schema;
    std::string output_schema;
    std::string summary;
};

struct BrokerDescribeReplyDto {
    std::uint32_t service_id{0};
    std::string name;
    std::string summary;
    bool implemented{true};
    std::vector<BrokerMethodSchemaDto> methods;
};

struct BrokerAuditEntryDto {
    std::uint64_t timestamp_ms{0};
    std::uint32_t pid{0};
    std::string app_id;
    std::uint32_t service_id{0};
    std::uint32_t method_id{0};
    std::uint32_t status_code{0};
    std::string detail;
};

struct BrokerAuditLogReplyDto {
    std::vector<BrokerAuditEntryDto> entries;
};

struct BrokerRegisterContextRequestDto {
    std::string app_id;
    std::vector<std::string> capabilities;
    bool privileged{false};
};

struct BrokerRegisterContextReplyDto {
    bool accepted{false};
    std::uint32_t pid{0};
    std::uint32_t uid{0};
};

struct BrokerRegisterWorkerRequestDto {
    std::uint32_t worker_pid{0};
    std::string app_id;
    std::vector<std::string> capabilities;
    bool privileged{false};
};

struct BrokerRegisterWorkerReplyDto {
    bool accepted{false};
    std::uint32_t worker_pid{0};
};

struct BrokerRevokeWorkerRequestDto {
    std::uint32_t worker_pid{0};
};

struct BrokerRevokeWorkerReplyDto {
    bool revoked{false};
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(BrokerServiceSummaryDto, service_id, name, summary,
                                                implemented, method_count)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(BrokerListServicesReplyDto, services)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(BrokerDescribeRequestDto, service_id)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(BrokerMethodSchemaDto, method_id, name, capability,
                                                risk, mode, input_schema, output_schema, summary)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(BrokerDescribeReplyDto, service_id, name, summary,
                                                implemented, methods)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(BrokerAuditEntryDto, timestamp_ms, pid, app_id,
                                                service_id, method_id, status_code, detail)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(BrokerAuditLogReplyDto, entries)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(BrokerRegisterContextRequestDto, app_id,
                                                capabilities, privileged)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(BrokerRegisterContextReplyDto, accepted, pid, uid)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(BrokerRegisterWorkerRequestDto, worker_pid, app_id,
                                                capabilities, privileged)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(BrokerRegisterWorkerReplyDto, accepted, worker_pid)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(BrokerRevokeWorkerRequestDto, worker_pid)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(BrokerRevokeWorkerReplyDto, revoked)

// ---------------------------------------------------------------------------
// 2. prism.settings (SQLite WAL backed)
// ---------------------------------------------------------------------------

enum class SettingsMethod : std::uint32_t {
    Get = 1,
    Set = 2,
    Remove = 3,
    ListPrefix = 4,
};

enum class SettingsTopic : std::uint32_t {
    Changed = 1,
};

struct SettingsKeyRequestDto {
    std::string key;
};

struct SettingsSetRequestDto {
    std::string key;
    std::string value_json;
};

struct SettingsEntryDto {
    std::string key;
    std::string value_json;
    std::uint64_t updated_ms{0};
};

struct SettingsGetReplyDto {
    bool found{false};
    SettingsEntryDto entry;
};

struct SettingsListRequestDto {
    std::string prefix;
    std::uint32_t limit{128};
};

struct SettingsListReplyDto {
    std::vector<SettingsEntryDto> entries;
};

struct SettingsSubscribeFilterDto {
    std::string prefix;
};

struct SettingsChangedEventDto {
    std::string key;
    std::string value_json;
    bool removed{false};
    std::uint64_t updated_ms{0};
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SettingsKeyRequestDto, key)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SettingsSetRequestDto, key, value_json)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SettingsEntryDto, key, value_json, updated_ms)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SettingsGetReplyDto, found, entry)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SettingsListRequestDto, prefix, limit)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SettingsListReplyDto, entries)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SettingsSubscribeFilterDto, prefix)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SettingsChangedEventDto, key, value_json, removed,
                                                updated_ms)

// ---------------------------------------------------------------------------
// 3. prism.fs (sandboxed async file & fd service)
// ---------------------------------------------------------------------------

enum class FsMethod : std::uint32_t {
    ReadText = 1,
    WriteAtomic = 2,
    Stat = 3,
    ListDir = 4,
    OpenFd = 5,
    GrantSessionPath = 6,
    ReadGrantedText = 7,
    WriteGrantedAtomic = 8,
    OpenGrantedFd = 9,
    ListGrantedDir = 10,
};

struct FsPathRequestDto {
    std::string path;
    bool writable{false};
};

struct FsReadTextReplyDto {
    std::string content;
    std::uint64_t size_bytes{0};
    std::uint64_t mtime_ms{0};
};

struct FsWriteAtomicRequestDto {
    std::string path;
    std::string content;
    bool create_parents{true};
};

struct FsWriteAtomicReplyDto {
    std::uint64_t bytes_written{0};
    std::uint64_t mtime_ms{0};
};

struct FsStatReplyDto {
    bool exists{false};
    bool is_directory{false};
    bool is_regular_file{false};
    std::uint64_t size_bytes{0};
    std::uint64_t mtime_ms{0};
};

struct FsDirEntryDto {
    std::string name;
    bool is_directory{false};
    std::uint64_t size_bytes{0};
};

struct FsListDirReplyDto {
    std::vector<FsDirEntryDto> entries;
};

struct FsOpenFdReplyDto {
    std::uint64_t size_bytes{0};
    bool writable{false};
};

struct FsGrantPathRequestDto {
    std::string app_id;
    std::string absolute_path;
    bool allow_write{false};
};

struct FsGrantPathReplyDto {
    bool granted{false};
};

struct FsGrantRequestDto {
    std::string grant_id;
    std::string sub_path;
    bool writable{false};
};

struct FsWriteGrantedAtomicRequestDto {
    std::string grant_id;
    std::string sub_path;
    std::string content;
    bool create_parents{false};
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FsPathRequestDto, path, writable)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FsReadTextReplyDto, content, size_bytes, mtime_ms)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FsWriteAtomicRequestDto, path, content,
                                                create_parents)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FsWriteAtomicReplyDto, bytes_written, mtime_ms)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FsStatReplyDto, exists, is_directory,
                                                is_regular_file, size_bytes, mtime_ms)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FsDirEntryDto, name, is_directory, size_bytes)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FsListDirReplyDto, entries)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FsOpenFdReplyDto, size_bytes, writable)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FsGrantPathRequestDto, app_id, absolute_path,
                                                allow_write)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FsGrantPathReplyDto, granted)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FsGrantRequestDto, grant_id, sub_path, writable)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FsWriteGrantedAtomicRequestDto, grant_id, sub_path,
                                                content, create_parents)

// ---------------------------------------------------------------------------
// 4. prism.system (hardware info, clock, Pi 4B thermal & power telemetry)
// ---------------------------------------------------------------------------

enum class SystemMethod : std::uint32_t {
    GetInfo = 1,
    GetTelemetry = 2,
    GetClock = 3,
};

struct SystemInfoReplyDto {
    std::string hostname;
    std::string kernel_release;
    std::string architecture;
    std::uint32_t cpu_cores{0};
    std::uint64_t memory_total_kb{0};
    std::uint64_t memory_available_kb{0};
    std::uint64_t uptime_sec{0};
};

struct SystemTelemetryReplyDto {
    double cpu_temp_c{0.0};
    bool temp_available{false};
    std::uint32_t throttled_flags{0};
    bool under_voltage_now{false};
    bool under_voltage_occurred{false};
    double load_avg_1m{0.0};
    double load_avg_5m{0.0};
};

struct SystemClockReplyDto {
    std::uint64_t wall_epoch_ms{0};
    std::uint64_t monotonic_ms{0};
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SystemInfoReplyDto, hostname, kernel_release,
                                                architecture, cpu_cores, memory_total_kb,
                                                memory_available_kb, uptime_sec)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SystemTelemetryReplyDto, cpu_temp_c, temp_available,
                                                throttled_flags, under_voltage_now,
                                                under_voltage_occurred, load_avg_1m, load_avg_5m)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SystemClockReplyDto, wall_epoch_ms, monotonic_ms)

// ---------------------------------------------------------------------------
// 5. prism.apps (thin facade over installed packages & launcher)
// ---------------------------------------------------------------------------

enum class AppsMethod : std::uint32_t {
    ListInstalled = 1,
    Launch = 2,
};

struct InstalledAppDto {
    std::string app_id;
    std::string name;
    std::string version;
    bool has_lumen_ui{false};
    std::vector<std::string> capabilities;
};

struct AppsListInstalledReplyDto {
    std::vector<InstalledAppDto> apps;
};

struct AppsLaunchRequestDto {
    std::string app_id;
};

struct AppsLaunchReplyDto {
    bool queued{false};
    std::uint64_t launch_request_id{0};
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(InstalledAppDto, app_id, name, version,
                                                has_lumen_ui, capabilities)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(AppsListInstalledReplyDto, apps)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(AppsLaunchRequestDto, app_id)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(AppsLaunchReplyDto, queued, launch_request_id)

// ---------------------------------------------------------------------------
// 6–8. Frozen Stage 2.5 Contracts: prism.net, prism.audio, prism.media
//      (Method IDs, DTOs, and VideoSurface spec frozen in Stage 2.3.5)
// ---------------------------------------------------------------------------

enum class NetMethod : std::uint32_t {
    HttpRequest = 1,
    OpenSseStream = 2,
    WebSocketConnect = 3,
    GetNetworkState = 4,
};

enum class NetTopic : std::uint32_t {
    SseChunk = 1,
    NetworkStateChanged = 2,
};

struct NetHttpRequestDto {
    std::string method;
    std::string url;
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
    std::uint32_t timeout_ms{15000};
};

struct NetHttpReplyDto {
    std::uint32_t http_status{0};
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
};

struct NetSseChunkEventDto {
    std::string stream_id;
    std::string event_name;
    std::string data;
    bool done{false};
};

struct NetStateReplyDto {
    bool online{false};
    std::string active_interface;
    std::string ipv4_address;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(NetHttpRequestDto, method, url, headers, body,
                                                timeout_ms)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(NetHttpReplyDto, http_status, headers, body)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(NetSseChunkEventDto, stream_id, event_name, data,
                                                done)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(NetStateReplyDto, online, active_interface,
                                                ipv4_address)

enum class AudioMethod : std::uint32_t {
    GetState = 1,
    SetVolume = 2,
    SetMute = 3,
    ListDevices = 4,
    SelectDevice = 5,
    StartCapture = 6,
    StopCapture = 7,
};

enum class AudioTopic : std::uint32_t {
    StateChanged = 1,
};

struct AudioStateDto {
    double volume{1.0};
    bool muted{false};
    std::string active_device_id;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(AudioStateDto, volume, muted, active_device_id)

enum class MediaMethod : std::uint32_t {
    Open = 1,
    Play = 2,
    Pause = 3,
    Seek = 4,
    Stop = 5,
    SetRate = 6,
    Probe = 7,
    ExtractThumbnail = 8,
};

enum class MediaTopic : std::uint32_t {
    PlaybackState = 1,
    SurfaceReady = 2,
};

enum class VideoFitMode : std::uint8_t {
    Contain = 0,
    Cover = 1,
    Fill = 2,
};

struct VideoSurfaceSpecDto {
    std::string stream_id;
    std::uint32_t width{0};
    std::uint32_t height{0};
    std::uint32_t drm_fourcc{0};
    std::uint8_t fit_mode{static_cast<std::uint8_t>(VideoFitMode::Contain)};
    bool zero_copy_dmabuf{false};
};

struct MediaOpenRequestDto {
    std::string source_uri;
    bool use_attached_fd{false};
    bool hardware_decode{true};
};

struct MediaPlaybackStateDto {
    std::string stream_id;
    bool playing{false};
    double position_sec{0.0};
    double duration_sec{0.0};
    double playback_rate{1.0};
    VideoSurfaceSpecDto surface;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(VideoSurfaceSpecDto, stream_id, width, height,
                                                drm_fourcc, fit_mode, zero_copy_dmabuf)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(MediaOpenRequestDto, source_uri, use_attached_fd,
                                                hardware_decode)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(MediaPlaybackStateDto, stream_id, playing,
                                                position_sec, duration_sec, playback_rate, surface)

// ---------------------------------------------------------------------------
// 15. prism.file_chooser (system-level sandboxed file chooser broker)
// ---------------------------------------------------------------------------

enum class FileChooserMethod : std::uint32_t {
    Open = 1,
    Cancel = 2,
    RegisterProvider = 3,
    Complete = 4,
};

enum class FileChooserTopic : std::uint32_t {
    Requests = 1,
};

enum class FileChooserMode : std::uint8_t {
    OpenFile = 0,
    OpenFiles = 1,
    SaveFile = 2,
    SelectFolder = 3,
};

struct FileFilterDto {
    std::string label;
    std::vector<std::string> globs;
    std::vector<std::string> mime_types;
};

struct FileChooserOpenRequestDto {
    std::uint8_t mode{static_cast<std::uint8_t>(FileChooserMode::OpenFile)};
    std::string title;
    std::string accept_label;
    std::string parent_window;
    std::string suggested_name;
    std::string initial_dir_token;
    std::vector<FileFilterDto> filters;
    std::uint32_t max_items{32};
    bool request_write{false};
};

struct GrantedFileItemDto {
    std::string grant_id;
    std::string display_name;
    std::string mime_type;
    std::uint64_t size_bytes{0};
    std::uint64_t mtime_ms{0};
    bool is_directory{false};
    bool writable{false};
};

struct FileChooserOpenReplyDto {
    bool accepted{false};
    std::vector<GrantedFileItemDto> items;
};

struct FileChooserCancelRequestDto {
    std::uint64_t request_id{0};
};

struct FileChooserCancelReplyDto {
    bool cancelled{false};
};

struct FileChooserRegisterProviderRequestDto {
    std::string provider_name;
    std::string version;
};

struct FileChooserRegisterProviderReplyDto {
    bool registered{false};
};

struct FileChooserDispatchEventDto {
    std::string kind; // "open" | "cancel"
    std::uint64_t dispatch_id{0};
    std::string caller_app_id;
    std::string resolved_initial_dir;
    FileChooserOpenRequestDto request;
};

struct FileChooserCompleteRequestDto {
    std::uint64_t dispatch_id{0};
    bool accepted{false};
    std::vector<std::string> selected_paths;
};

struct FileChooserCompleteReplyDto {
    bool recorded{false};
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FileFilterDto, label, globs, mime_types)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FileChooserOpenRequestDto, mode, title,
                                                accept_label, parent_window, suggested_name,
                                                initial_dir_token, filters, max_items,
                                                request_write)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(GrantedFileItemDto, grant_id, display_name,
                                                mime_type, size_bytes, mtime_ms, is_directory,
                                                writable)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FileChooserOpenReplyDto, accepted, items)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FileChooserCancelRequestDto, request_id)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FileChooserCancelReplyDto, cancelled)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FileChooserRegisterProviderRequestDto,
                                                provider_name, version)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FileChooserRegisterProviderReplyDto, registered)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FileChooserDispatchEventDto, kind, dispatch_id,
                                                caller_app_id, resolved_initial_dir, request)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FileChooserCompleteRequestDto, dispatch_id,
                                                accepted, selected_paths)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FileChooserCompleteReplyDto, recorded)

} // namespace prism::svc
