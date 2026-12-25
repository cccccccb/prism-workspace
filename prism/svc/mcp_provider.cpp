#include "prism/mcp/provider_abi.h"
#include "prism/mcp/provider_dto.hpp"
#include "prism/protocols/apps.hpp"
#include "prism/protocols/broker.hpp"
#include "prism/protocols/fs.hpp"
#include "prism/protocols/notify.hpp"
#include "prism/protocols/settings.hpp"
#include "prism/protocols/system.hpp"
#include "prism/svc/transport.hpp"

#include <array>
#include <chrono>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {

constexpr std::string_view kProviderId = "prismd";
constexpr std::string_view kDefaultAppId = "prism.mcp.agent";
constexpr std::string_view kDefaultFsPath = ".";
constexpr std::string_view kErrInvalidArgument = "invalid_argument";
constexpr std::string_view kErrNotFound = "not_found";
constexpr std::string_view kErrPermissionDenied = "permission_denied";
constexpr std::string_view kErrUnavailable = "unavailable";
constexpr std::string_view kErrTimeout = "timeout";
constexpr std::string_view kErrInternalError = "internal_error";
constexpr std::string_view kErrUnknownTool = "unknown_tool";

constexpr std::string_view kToolListServices = "prism_list_services";
constexpr std::string_view kToolSystemInfo = "prism_system_info";
constexpr std::string_view kToolSettingsGet = "prism_settings_get";
constexpr std::string_view kToolSettingsSet = "prism_settings_set";
constexpr std::string_view kToolFsList = "prism_fs_list";
constexpr std::string_view kToolFsRead = "prism_fs_read";
constexpr std::string_view kToolFsWrite = "prism_fs_write";
constexpr std::string_view kToolNotifySend = "prism_notify_send";
constexpr std::string_view kToolNotifyClose = "prism_notify_close";
constexpr std::string_view kToolCallService = "prism_call_service";

std::optional<prism::proto::notify::Tone> ParseNotifyTone(std::string_view raw) noexcept
{
    static constexpr std::array<std::pair<std::string_view, prism::proto::notify::Tone>, 4> kTones =
        {{
            {"info", prism::proto::notify::Tone::Info},
            {"success", prism::proto::notify::Tone::Success},
            {"warning", prism::proto::notify::Tone::Warning},
            {"error", prism::proto::notify::Tone::Error},
        }};

    for (const auto &[name, tone] : kTones) {
        if (name == raw) {
            return tone;
        }
    }
    return std::nullopt;
}

class ServiceReplyCollector {
public:
    ServiceReplyCollector(std::uint64_t target_id, bool &done, prism::svc::Frame &out) noexcept
        : target_id_(target_id), done_(done), out_(out)
    {
    }

    void operator()(const prism::svc::Frame &frame) const
    {
        if (frame.header.req_id == target_id_) {
            out_ = frame;
            done_ = true;
        }
    }

private:
    std::uint64_t target_id_;
    bool &done_;
    prism::svc::Frame &out_;
};

class ServiceEventNoop {
public:
    void operator()(const prism::svc::Frame &) const noexcept
    {
    }
};

struct ServiceCallOutcome {
    bool transport_ok{false};
    prism::svc::Status status{prism::svc::Status::Unavailable};
    nlohmann::json payload = nlohmann::json::object();
    std::string detail;
};

struct DaemonOverviewDto {
    bool connected{false};
    std::string agent_app_id;
    bool allow_system_write{false};
    std::size_t service_count{0};
    nlohmann::json services = nlohmann::json::array();
    std::string error;
};

struct ServiceListResultDto {
    std::vector<nlohmann::json> services;
};

struct SystemInfoResultDto {
    nlohmann::json info = nlohmann::json::object();
    nlohmann::json telemetry = nlohmann::json::object();
};

struct SettingsWriteResultDto {
    nlohmann::json write = nlohmann::json::object();
    nlohmann::json verified_readback = nlohmann::json::object();
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(DaemonOverviewDto, connected, agent_app_id, allow_system_write,
                                   service_count, services, error)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(ServiceListResultDto, services)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(SystemInfoResultDto, info, telemetry)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(SettingsWriteResultDto, write, verified_readback)

std::string ErrorCodeFromStatus(prism::svc::Status status)
{
    switch (status) {
    case prism::svc::Status::InvalidArgument:
        return std::string(kErrInvalidArgument);
    case prism::svc::Status::PermissionDenied:
        return std::string(kErrPermissionDenied);
    case prism::svc::Status::NotFound:
        return std::string(kErrNotFound);
    case prism::svc::Status::Unavailable:
        return std::string(kErrUnavailable);
    case prism::svc::Status::Timeout:
        return std::string(kErrTimeout);
    case prism::svc::Status::Ok:
    case prism::svc::Status::RequiresConfirmation:
    case prism::svc::Status::Busy:
    case prism::svc::Status::Cancelled:
    case prism::svc::Status::InternalError:
        return std::string(kErrInternalError);
    }

    return std::string(kErrInternalError);
}

class PrismdMcpProvider {
public:
    explicit PrismdMcpProvider(const nlohmann::json &config)
    {
        if (const auto sock = prism::mcp::GetJsonString(config, prism::mcp::kConfigKeySvcSocket)) {
            svc_socket_ = *sock;
        }
        app_id_ = prism::mcp::GetJsonString(config, prism::mcp::kConfigKeyAppId)
                      .value_or(std::string(kDefaultAppId));
        allow_system_write_ =
            prism::mcp::GetJsonBool(config, prism::mcp::kConfigKeyAllowSystemWrite, false);
    }

    ~PrismdMcpProvider()
    {
        conn_.Disconnect();
    }

    prism::mcp::ProviderInvokeReplyDto Invoke(std::string_view tool_name,
                                              const nlohmann::json &args)
    {
        using HandlerFn =
            prism::mcp::ProviderInvokeReplyDto (PrismdMcpProvider::*)(const nlohmann::json &);

        struct Entry {
            std::string_view name;
            HandlerFn fn;
        };

        static constexpr std::array<Entry, 10> kTable = {{
            {kToolListServices, &PrismdMcpProvider::ListServices},
            {kToolSystemInfo, &PrismdMcpProvider::SystemInfo},
            {kToolSettingsGet, &PrismdMcpProvider::SettingsGet},
            {kToolSettingsSet, &PrismdMcpProvider::SettingsSet},
            {kToolFsList, &PrismdMcpProvider::FsList},
            {kToolFsRead, &PrismdMcpProvider::FsRead},
            {kToolFsWrite, &PrismdMcpProvider::FsWrite},
            {kToolNotifySend, &PrismdMcpProvider::NotifySend},
            {kToolNotifyClose, &PrismdMcpProvider::NotifyClose},
            {kToolCallService, &PrismdMcpProvider::CallServiceTool},
        }};

        for (const auto &entry : kTable) {
            if (entry.name == tool_name) {
                return (this->*entry.fn)(args);
            }
        }

        return prism::mcp::MakeProviderError(std::string(kErrUnknownTool), std::string(tool_name));
    }

    prism::mcp::ProviderOverviewReplyDto Overview()
    {
        std::string err;
        const bool ok = EnsureConnected(&err);

        DaemonOverviewDto daemon;
        daemon.connected = ok;
        daemon.agent_app_id = app_id_;
        daemon.allow_system_write = allow_system_write_;
        daemon.error = ok ? std::string{} : err;

        nlohmann::json installed_apps = nlohmann::json::array();
        if (ok) {
            const auto listed = CallService(
                prism::proto::broker::kServiceId,
                static_cast<std::uint32_t>(prism::proto::broker::Method::ListServices), {});
            if (listed.transport_ok && listed.status == prism::svc::Status::Ok &&
                listed.payload.contains("services")) {
                daemon.services = listed.payload["services"];
                daemon.service_count = daemon.services.size();
            }

            const auto apps = CallService(
                prism::proto::apps::kServiceId,
                static_cast<std::uint32_t>(prism::proto::apps::Method::ListInstalled), {});
            if (apps.transport_ok && apps.status == prism::svc::Status::Ok &&
                apps.payload.contains("apps")) {
                installed_apps = apps.payload["apps"];
            }
        }

        prism::mcp::ProviderOverviewReplyDto reply;
        reply.ok = ok;
        reply.fragment = {
            {"daemon", nlohmann::json(daemon)},
            {"installed_apps", installed_apps},
        };
        reply.summary_vars = {
            {"daemon_state", ok ? "connected" : "offline"},
            {"service_count", std::to_string(daemon.service_count)},
            {"app_count", std::to_string(installed_apps.size())},
        };
        return reply;
    }

private:
    bool EnsureConnected(std::string *diagnostic)
    {
        if (conn_.Connected() && context_registered_) {
            return true;
        }

        conn_.Disconnect();
        context_registered_ = false;

        const auto path =
            svc_socket_.empty() ? prism::svc::ResolveDefaultSocketPath() : svc_socket_;
        if (!conn_.Connect(path)) {
            if (diagnostic) {
                *diagnostic = "Failed to connect to prismd socket '" + path.string() + "'";
            }
            return false;
        }

        prism::proto::broker::RegisterContext req;
        req.app_id = app_id_;
        req.privileged = false;
        req.capabilities = {
            PRISM_SVC_CAP_BROKER_INSPECT, PRISM_SVC_CAP_SETTINGS_READ,
            PRISM_SVC_CAP_SETTINGS_WRITE, PRISM_SVC_CAP_FS_READ,
            PRISM_SVC_CAP_FS_WRITE,       PRISM_SVC_CAP_SYSTEM_INFO,
            PRISM_SVC_CAP_APPS_READ,      PRISM_SVC_CAP_APPS_LAUNCH,
            PRISM_SVC_CAP_DIALOG,         PRISM_SVC_CAP_NOTIFY,
            PRISM_SVC_CAP_SHORTCUTS_READ, PRISM_SVC_CAP_PRESETS_READ,
            PRISM_SVC_CAP_PRESETS_WRITE,  PRISM_SVC_CAP_PRESETS_RECOMMEND,
        };
        if (allow_system_write_) {
            req.capabilities.push_back(PRISM_SVC_CAP_SYSTEM_SETTINGS_WRITE);
            req.capabilities.push_back(PRISM_SVC_CAP_DIALOG_SYSTEM);
            req.capabilities.push_back(PRISM_SVC_CAP_NOTIFY_SYSTEM);
            req.capabilities.push_back(PRISM_SVC_CAP_SHORTCUTS_MANAGE);
        }

        context_registered_ = true;
        const auto outcome = CallService(
            prism::proto::broker::kServiceId,
            static_cast<std::uint32_t>(prism::proto::broker::Method::RegisterClientContext),
            nlohmann::json(req), 3000);
        if (!outcome.transport_ok || outcome.status != prism::svc::Status::Ok) {
            context_registered_ = false;
            conn_.Disconnect();
            if (diagnostic) {
                *diagnostic = "Broker rejected MCP context registration: " + outcome.detail;
            }
            return false;
        }

        return true;
    }

    ServiceCallOutcome CallService(prism::svc::ServiceId service, std::uint32_t method_id,
                                   const nlohmann::json &request, int timeout_ms = 5000)
    {
        ServiceCallOutcome outcome;
        std::string connect_err;
        if (!EnsureConnected(&connect_err)) {
            outcome.status = prism::svc::Status::Unavailable;
            outcome.detail = connect_err;
            return outcome;
        }

        const std::string body = request.is_null() ? std::string("{}") : request.dump();
        const std::span<const std::uint8_t> bytes(
            reinterpret_cast<const std::uint8_t *>(body.data()), body.size());

        bool done = false;
        prism::svc::Frame reply;
        const std::uint64_t req_id = conn_.SendCall(
            service, method_id, bytes, static_cast<std::uint8_t>(prism::svc::FrameFlags::JsonDto));
        if (req_id == 0) {
            conn_.Disconnect();
            context_registered_ = false;
            outcome.status = prism::svc::Status::Unavailable;
            outcome.detail = "Failed to send UDS frame to prismd";
            return outcome;
        }

        conn_.SetHandlers(ServiceReplyCollector(req_id, done, reply), ServiceEventNoop{});
        const auto deadline =
            std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        while (!done && conn_.Connected() && std::chrono::steady_clock::now() < deadline) {
            conn_.Pump(20);
        }
        conn_.SetHandlers(ServiceEventNoop{}, ServiceEventNoop{});

        if (!done) {
            if (!conn_.Connected()) {
                context_registered_ = false;
            }
            outcome.status = prism::svc::Status::Timeout;
            outcome.detail = "Timed out waiting for prismd reply";
            return outcome;
        }

        outcome.transport_ok = true;
        outcome.status = static_cast<prism::svc::Status>(reply.header.status_code);
        if (reply.attached_fd >= 0) {
            ::close(reply.attached_fd);
        }

        if (!reply.payload.empty()) {
            const std::string text(reinterpret_cast<const char *>(reply.payload.data()),
                                   reply.payload.size());
            const auto parsed = nlohmann::json::parse(text, nullptr, false);
            if (!parsed.is_discarded()) {
                outcome.payload = parsed;
                if (parsed.is_object() && parsed.contains("detail") &&
                    parsed["detail"].is_string()) {
                    outcome.detail = parsed["detail"].get<std::string>();
                }
            } else {
                outcome.detail = text;
            }
        }
        if (outcome.detail.empty()) {
            outcome.detail = std::string(prism::svc::StatusName(outcome.status));
        }

        return outcome;
    }

    prism::mcp::ProviderInvokeReplyDto MakeSvcError(const ServiceCallOutcome &outcome) const
    {
        return prism::mcp::MakeProviderError(ErrorCodeFromStatus(outcome.status), outcome.detail,
                                             {{"agent_app_id", app_id_}});
    }

    prism::mcp::ProviderInvokeReplyDto ListServices(const nlohmann::json &args)
    {
        const auto listed =
            CallService(prism::proto::broker::kServiceId,
                        static_cast<std::uint32_t>(prism::proto::broker::Method::ListServices), {});
        if (!listed.transport_ok || listed.status != prism::svc::Status::Ok) {
            return MakeSvcError(listed);
        }

        const bool include_methods = prism::mcp::GetJsonBool(args, "include_methods", true);
        ServiceListResultDto dto;
        if (listed.payload.contains("services") && listed.payload["services"].is_array()) {
            for (const auto &entry : listed.payload["services"]) {
                if (!include_methods || !entry.contains("service_id")) {
                    dto.services.push_back(entry);
                    continue;
                }
                prism::proto::broker::Describe req;
                req.service_id = entry["service_id"].get<std::uint32_t>();
                const auto desc = CallService(
                    prism::proto::broker::kServiceId,
                    static_cast<std::uint32_t>(prism::proto::broker::Method::DescribeService),
                    nlohmann::json(req));
                dto.services.push_back((desc.transport_ok && desc.status == prism::svc::Status::Ok)
                                           ? desc.payload
                                           : entry);
            }
        }

        return prism::mcp::MakeProviderOk(nlohmann::json(dto), true,
                                          {{"service_count", std::to_string(dto.services.size())}});
    }

    prism::mcp::ProviderInvokeReplyDto SystemInfo(const nlohmann::json &)
    {
        const auto info =
            CallService(prism::proto::system::kServiceId,
                        static_cast<std::uint32_t>(prism::proto::system::Method::GetInfo), {});
        if (!info.transport_ok || info.status != prism::svc::Status::Ok) {
            return MakeSvcError(info);
        }

        const auto telemetry =
            CallService(prism::proto::system::kServiceId,
                        static_cast<std::uint32_t>(prism::proto::system::Method::GetTelemetry), {});
        const SystemInfoResultDto dto{
            info.payload,
            telemetry.status == prism::svc::Status::Ok ? telemetry.payload
                                                       : nlohmann::json::object(),
        };
        return prism::mcp::MakeProviderOk(nlohmann::json(dto), true);
    }

    prism::mcp::ProviderInvokeReplyDto SettingsGet(const nlohmann::json &args)
    {
        const auto key = prism::mcp::GetJsonString(args, "key");
        if (!key || key->empty()) {
            return prism::mcp::MakeProviderError(std::string(kErrInvalidArgument),
                                                 "Missing required parameter 'key'");
        }

        const prism::proto::settings::Get req{*key};
        const auto res = CallService(
            prism::proto::settings::kServiceId,
            static_cast<std::uint32_t>(prism::proto::settings::Method::Get), nlohmann::json(req));
        if (!res.transport_ok || res.status != prism::svc::Status::Ok) {
            return MakeSvcError(res);
        }

        const bool found = res.payload.value("found", false);
        return prism::mcp::MakeProviderOk(res.payload, true,
                                          {{"key", *key}, {"found", found ? "true" : "false"}});
    }

    prism::mcp::ProviderInvokeReplyDto SettingsSet(const nlohmann::json &args)
    {
        const auto key = prism::mcp::GetJsonString(args, "key");
        const auto value_json = prism::mcp::GetJsonString(args, "value_json");
        if (!key || key->empty() || !value_json) {
            return prism::mcp::MakeProviderError(std::string(kErrInvalidArgument),
                                                 "Parameters 'key' and 'value_json' are required");
        }

        const prism::proto::settings::Set req{*key, *value_json};
        const auto res = CallService(
            prism::proto::settings::kServiceId,
            static_cast<std::uint32_t>(prism::proto::settings::Method::Set), nlohmann::json(req));
        if (!res.transport_ok || res.status != prism::svc::Status::Ok) {
            return MakeSvcError(res);
        }

        const prism::proto::settings::Get verify_req{*key};
        const auto verify =
            CallService(prism::proto::settings::kServiceId,
                        static_cast<std::uint32_t>(prism::proto::settings::Method::Get),
                        nlohmann::json(verify_req));
        const bool verified = verify.transport_ok && verify.status == prism::svc::Status::Ok &&
                              verify.payload.value("found", false);
        const SettingsWriteResultDto dto{res.payload, verify.payload};
        return prism::mcp::MakeProviderOk(nlohmann::json(dto), verified, {{"key", *key}});
    }

    prism::mcp::ProviderInvokeReplyDto FsList(const nlohmann::json &args)
    {
        const std::string path =
            prism::mcp::GetJsonString(args, "path").value_or(std::string(kDefaultFsPath));
        const prism::proto::fs::ListDir req{path, false};
        const auto res = CallService(prism::proto::fs::kServiceId,
                                     static_cast<std::uint32_t>(prism::proto::fs::Method::ListDir),
                                     nlohmann::json(req));
        if (!res.transport_ok || res.status != prism::svc::Status::Ok) {
            return MakeSvcError(res);
        }

        return prism::mcp::MakeProviderOk(res.payload, true, {{"path", path}});
    }

    prism::mcp::ProviderInvokeReplyDto FsRead(const nlohmann::json &args)
    {
        const auto path = prism::mcp::GetJsonString(args, "path");
        if (!path || path->empty()) {
            return prism::mcp::MakeProviderError(std::string(kErrInvalidArgument),
                                                 "Missing required parameter 'path'");
        }

        const prism::proto::fs::ReadText req{*path, false};
        const auto res = CallService(prism::proto::fs::kServiceId,
                                     static_cast<std::uint32_t>(prism::proto::fs::Method::ReadText),
                                     nlohmann::json(req));
        if (!res.transport_ok || res.status != prism::svc::Status::Ok) {
            return MakeSvcError(res);
        }

        return prism::mcp::MakeProviderOk(res.payload, true, {{"path", *path}});
    }

    prism::mcp::ProviderInvokeReplyDto FsWrite(const nlohmann::json &args)
    {
        const auto path = prism::mcp::GetJsonString(args, "path");
        const auto content = prism::mcp::GetJsonString(args, "content");
        if (!path || path->empty() || !content) {
            return prism::mcp::MakeProviderError(std::string(kErrInvalidArgument),
                                                 "Parameters 'path' and 'content' are required");
        }

        const prism::proto::fs::WriteAtomic req{*path, *content, true};
        const auto res = CallService(
            prism::proto::fs::kServiceId,
            static_cast<std::uint32_t>(prism::proto::fs::Method::WriteAtomic), nlohmann::json(req));
        if (!res.transport_ok || res.status != prism::svc::Status::Ok) {
            return MakeSvcError(res);
        }

        return prism::mcp::MakeProviderOk(
            res.payload, true,
            {{"path", *path},
             {"bytes_written",
              std::to_string(res.payload.value("bytes_written", std::uint64_t{0}))}});
    }

    prism::mcp::ProviderInvokeReplyDto NotifySend(const nlohmann::json &args)
    {
        const auto title = prism::mcp::GetJsonString(args, "title");
        if (!title || title->empty()) {
            return prism::mcp::MakeProviderError(std::string(kErrInvalidArgument),
                                                 "Missing required parameter 'title'");
        }

        const std::string tone_name = prism::mcp::GetJsonString(args, "tone").value_or("info");
        const auto tone = ParseNotifyTone(tone_name);
        if (!tone) {
            return prism::mcp::MakeProviderError(
                std::string(kErrInvalidArgument),
                "Parameter 'tone' must be one of: info, success, warning, error");
        }

        prism::proto::notify::Send req;
        req.scope = prism::proto::notify::Scope::Desktop;
        req.tone = *tone;
        req.title = *title;
        req.message = prism::mcp::GetJsonString(args, "message").value_or(std::string{});
        req.icon = prism::mcp::GetJsonString(args, "icon").value_or(std::string{});
        req.replace_key = prism::mcp::GetJsonString(args, "replace_key").value_or(std::string{});
        if (const auto timeout_ms = prism::mcp::GetJsonU32(args, "timeout_ms")) {
            req.timeout_ms = *timeout_ms;
        }

        const auto res = CallService(prism::proto::notify::kServiceId,
                                     static_cast<std::uint32_t>(prism::proto::notify::Method::Send),
                                     nlohmann::json(req));
        if (!res.transport_ok || res.status != prism::svc::Status::Ok) {
            return MakeSvcError(res);
        }

        const auto nid = res.payload.value("notification_id", std::uint64_t{0});
        return prism::mcp::MakeProviderOk(
            res.payload, nid != 0U, {{"notification_id", std::to_string(nid)}, {"title", *title}});
    }

    prism::mcp::ProviderInvokeReplyDto NotifyClose(const nlohmann::json &args)
    {
        const auto nid = prism::mcp::GetJsonU64(args, "notification_id");
        if (!nid || *nid == 0U) {
            return prism::mcp::MakeProviderError(
                std::string(kErrInvalidArgument),
                "Parameter 'notification_id' must be a positive integer");
        }

        const prism::proto::notify::Close req{*nid};
        const auto res = CallService(
            prism::proto::notify::kServiceId,
            static_cast<std::uint32_t>(prism::proto::notify::Method::Close), nlohmann::json(req));
        if (!res.transport_ok || res.status != prism::svc::Status::Ok) {
            return MakeSvcError(res);
        }

        const bool closed = res.payload.value("closed", false);
        return prism::mcp::MakeProviderOk(
            res.payload, true,
            {{"notification_id", std::to_string(*nid)}, {"closed", closed ? "true" : "false"}});
    }

    prism::mcp::ProviderInvokeReplyDto CallServiceTool(const nlohmann::json &args)
    {
        auto svc_id = prism::mcp::GetJsonU32(args, "service_id");
        if (!svc_id) {
            if (const auto svc_name = prism::mcp::GetJsonString(args, "service_name");
                svc_name && !svc_name->empty()) {
                svc_id = static_cast<std::uint32_t>(prism::svc::ServiceIdFromName(*svc_name));
            }
        }
        const auto method_id = prism::mcp::GetJsonU32(args, "method_id");
        if (!svc_id || !method_id) {
            return prism::mcp::MakeProviderError(
                std::string(kErrInvalidArgument),
                "Parameters 'service_id' (or 'service_name') and 'method_id' are required");
        }

        const nlohmann::json payload = (args.is_object() && args.contains("payload"))
                                           ? args.at("payload")
                                           : nlohmann::json::object();
        const auto res =
            CallService(static_cast<prism::svc::ServiceId>(*svc_id), *method_id, payload);
        if (!res.transport_ok || res.status != prism::svc::Status::Ok) {
            return MakeSvcError(res);
        }

        return prism::mcp::MakeProviderOk(
            res.payload, true,
            {{"service_id", std::to_string(*svc_id)}, {"method_id", std::to_string(*method_id)}});
    }

    std::filesystem::path svc_socket_;
    std::string app_id_;
    bool allow_system_write_{false};
    prism::svc::ServiceClientConnection conn_;
    bool context_registered_{false};
};

PrismMcpProviderHandle *CreateProvider(const char *config_json)
{
    const nlohmann::json parsed = (config_json && config_json[0] != '\0')
                                      ? nlohmann::json::parse(config_json, nullptr, false)
                                      : nlohmann::json::object();
    return reinterpret_cast<PrismMcpProviderHandle *>(
        new PrismdMcpProvider(parsed.is_object() ? parsed : nlohmann::json::object()));
}

void DestroyProvider(PrismMcpProviderHandle *handle)
{
    delete reinterpret_cast<PrismdMcpProvider *>(handle);
}

int InvokeProvider(PrismMcpProviderHandle *handle, const char *tool_name,
                   const char *arguments_json, PrismMcpStringBuffer *out_reply_json)
{
    if (!handle || !tool_name || !out_reply_json) {
        return 0;
    }
    auto *provider = reinterpret_cast<PrismdMcpProvider *>(handle);
    const nlohmann::json parsed = (arguments_json && arguments_json[0] != '\0')
                                      ? nlohmann::json::parse(arguments_json, nullptr, false)
                                      : nlohmann::json::object();
    const auto reply =
        provider->Invoke(tool_name, parsed.is_object() ? parsed : nlohmann::json::object());
    return prism::mcp::WriteJsonToBuffer(nlohmann::json(reply), out_reply_json) ? 1 : 0;
}

int OverviewProvider(PrismMcpProviderHandle *handle, PrismMcpStringBuffer *out_overview_json)
{
    if (!handle || !out_overview_json) {
        return 0;
    }
    auto *provider = reinterpret_cast<PrismdMcpProvider *>(handle);
    const auto reply = provider->Overview();
    return prism::mcp::WriteJsonToBuffer(nlohmann::json(reply), out_overview_json) ? 1 : 0;
}

const PrismMcpProviderVTable kVTable = {
    PRISM_MCP_PROVIDER_ABI_VERSION,
    kProviderId.data(),
    CreateProvider,
    DestroyProvider,
    InvokeProvider,
    OverviewProvider,
    nullptr,
    prism::mcp::FreeStringBuffer,
};

} // namespace

extern "C" __attribute__((visibility("default"))) const PrismMcpProviderVTable *
prism_mcp_provider_entry(void)
{
    return &kVTable;
}
