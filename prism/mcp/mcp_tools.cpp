#include "mcp_protocol.hpp"

#include <array>
#include <string>
#include <utility>

namespace prism::mcp {

namespace {

static std::optional<std::string> GetStringArg(const nlohmann::json &args, std::string_view key)
{
    if (!args.is_object()) {
        return std::nullopt;
    }

    const std::string k(key);
    if (!args.contains(k) || !args.at(k).is_string()) {
        return std::nullopt;
    }

    return args.at(k).get<std::string>();
}

static bool GetBoolArg(const nlohmann::json &args, std::string_view key, bool fallback)
{
    if (!args.is_object()) {
        return fallback;
    }

    const std::string k(key);
    if (!args.contains(k) || !args.at(k).is_boolean()) {
        return fallback;
    }

    return args.at(k).get<bool>();
}

static std::optional<std::uint32_t> GetU32Arg(const nlohmann::json &args, std::string_view key)
{
    if (!args.is_object()) {
        return std::nullopt;
    }

    const std::string k(key);
    if (!args.contains(k) || !args.at(k).is_number_integer()) {
        return std::nullopt;
    }

    const auto val = args.at(k).get<std::int64_t>();
    if (val < 0) {
        return std::nullopt;
    }

    return static_cast<std::uint32_t>(val);
}

static std::optional<std::uint64_t> GetU64Arg(const nlohmann::json &args, std::string_view key)
{
    if (!args.is_object()) {
        return std::nullopt;
    }

    const std::string k(key);
    if (!args.contains(k) || !args.at(k).is_number_integer()) {
        return std::nullopt;
    }

    const auto val = args.at(k).get<std::int64_t>();
    if (val < 0) {
        return std::nullopt;
    }

    return static_cast<std::uint64_t>(val);
}

static bool ParseWireActionArgs(const nlohmann::json &args,
                                std::vector<lumen::HostActionArgDto> &out, std::string &error)
{
    out.clear();
    if (!args.is_object() || !args.contains(PRISM_MCP_ARG_ARGS)) {
        return true;
    }

    const auto &raw = args.at(PRISM_MCP_ARG_ARGS);
    if (!raw.is_array()) {
        error = "Parameter 'args' must be a JSON array of string, number, or boolean values";
        return false;
    }

    out.reserve(raw.size());
    for (std::size_t i = 0; i < raw.size(); ++i) {
        const auto &elem = raw[i];
        lumen::HostActionArgDto item;

        if (elem.is_string()) {
            item.kind = std::string(lumen::HostArgKindName(lumen::HostArgKind::String));
            item.string_value = elem.get<std::string>();
        } else if (elem.is_boolean()) {
            item.kind = std::string(lumen::HostArgKindName(lumen::HostArgKind::Bool));
            item.bool_value = elem.get<bool>();
        } else if (elem.is_number()) {
            item.kind = std::string(lumen::HostArgKindName(lumen::HostArgKind::Number));
            item.number_value = elem.get<double>();
        } else {
            error = "Unsupported element type at args[" + std::to_string(i) +
                    "]; expected string, number, or boolean";
            return false;
        }

        out.push_back(std::move(item));
    }

    return true;
}

class ToolHandlers {
public:
    ToolHandlers(PrismBridge &bridge, const McpCatalog &catalog, const McpErrorBuilder &errors,
                 const McpResponseFormatter &formatter)
        : bridge_(bridge), catalog_(catalog), errors_(errors), formatter_(formatter)
    {
    }

    McpToolResult Dispatch(McpToolType tool, const nlohmann::json &args)
    {
        using HandlerFn = McpToolResult (ToolHandlers::*)(const nlohmann::json &);

        struct Entry {
            McpToolType type;
            HandlerFn fn;
        };

        static constexpr std::array<Entry, 16> kTable = {{
            {McpToolType::ReadGuide, &ToolHandlers::ReadGuide},
            {McpToolType::GetOverview, &ToolHandlers::GetOverview},
            {McpToolType::ListServices, &ToolHandlers::ListServices},
            {McpToolType::GetWindowTree, &ToolHandlers::GetWindowTree},
            {McpToolType::SystemInfo, &ToolHandlers::SystemInfo},
            {McpToolType::LaunchApp, &ToolHandlers::LaunchApp},
            {McpToolType::WindowControl, &ToolHandlers::WindowControl},
            {McpToolType::SettingsGet, &ToolHandlers::SettingsGet},
            {McpToolType::SettingsSet, &ToolHandlers::SettingsSet},
            {McpToolType::FsList, &ToolHandlers::FsList},
            {McpToolType::FsRead, &ToolHandlers::FsRead},
            {McpToolType::FsWrite, &ToolHandlers::FsWrite},
            {McpToolType::LumenValidate, &ToolHandlers::LumenValidate},
            {McpToolType::CallService, &ToolHandlers::CallService},
            {McpToolType::InspectAppUi, &ToolHandlers::InspectAppUi},
            {McpToolType::InvokeAppAction, &ToolHandlers::InvokeAppAction},
        }};

        for (const auto &entry : kTable) {
            if (entry.type == tool) {
                return (this->*entry.fn)(args);
            }
        }

        return errors_.Build(tool, McpErrorCode::UnknownTool, std::string(ToolTypeName(tool)));
    }

private:
    McpToolResult ReadGuide(const nlohmann::json &args)
    {
        const std::string topic =
            GetStringArg(args, PRISM_MCP_ARG_TOPIC).value_or(PRISM_MCP_DEFAULT_GUIDE_TOPIC);
        const auto *spec = catalog_.FindGuideByTopic(topic);
        if (!spec) {
            return errors_.Build(McpToolType::ReadGuide, McpErrorCode::InvalidArgument,
                                 "Unknown guide topic '" + topic + "'");
        }

        const auto markdown = catalog_.ReadRelativeFile(spec->file);
        if (!markdown) {
            return errors_.Build(McpToolType::ReadGuide, McpErrorCode::NotFound,
                                 "Guide file '" + spec->file + "' missing");
        }

        const GuideResultDto dto{topic, spec->uri, *markdown};
        return formatter_.Ok(McpToolType::ReadGuide, nlohmann::json(dto), true,
                             {{PRISM_MCP_VAR_TOPIC, topic}});
    }

    McpToolResult GetOverview(const nlohmann::json &)
    {
        const auto outputs = bridge_.QueryWm(WmCommand::GetOutputs);
        const auto tree = bridge_.QueryWm(WmCommand::GetTree);
        const auto theme = bridge_.QueryOrSetTheme({}, {});

        std::string daemon_err;
        const bool daemon_ok = bridge_.EnsureDaemonConnected(&daemon_err);

        OverviewResultDto dto;
        dto.wm.connected = outputs.ok;
        dto.wm.outputs = outputs.ok ? outputs.data : nlohmann::json::object();
        dto.wm.tree = tree.ok ? tree.data : nlohmann::json::object();
        dto.wm.error = outputs.ok ? std::string{} : outputs.error;

        dto.theme.connected = theme.ok;
        dto.theme.id = theme.id;
        dto.theme.name = theme.name;
        dto.theme.color_scheme = theme.color_scheme;
        dto.theme.generation = theme.generation;

        dto.daemon.connected = daemon_ok;
        dto.daemon.agent_app_id = bridge_.Config().app_id;
        dto.daemon.allow_system_write = bridge_.Config().allow_system_write;
        dto.daemon.error = daemon_ok ? std::string{} : daemon_err;

        if (daemon_ok) {
            const auto svc_list = bridge_.CallService(
                svc::ServiceId::Broker, static_cast<std::uint32_t>(svc::BrokerMethod::ListServices),
                {});
            if (svc_list.transport_ok && svc_list.status == svc::Status::Ok &&
                svc_list.payload.contains(PRISM_MCP_KEY_SERVICES)) {
                dto.daemon.services = svc_list.payload[PRISM_MCP_KEY_SERVICES];
                dto.daemon.service_count = dto.daemon.services.size();
            }

            const auto app_list =
                bridge_.CallService(svc::ServiceId::Apps,
                                    static_cast<std::uint32_t>(svc::AppsMethod::ListInstalled), {});
            if (app_list.transport_ok && app_list.status == svc::Status::Ok &&
                app_list.payload.contains(PRISM_MCP_KEY_APPS)) {
                dto.installed_apps = app_list.payload[PRISM_MCP_KEY_APPS];
            }
        }

        const TemplateVars vars = {
            {PRISM_MCP_VAR_WM_STATE,
             outputs.ok ? PRISM_MCP_STATE_CONNECTED : PRISM_MCP_STATE_OFFLINE},
            {PRISM_MCP_VAR_DAEMON_STATE,
             daemon_ok ? PRISM_MCP_STATE_CONNECTED : PRISM_MCP_STATE_OFFLINE},
            {PRISM_MCP_VAR_SERVICE_COUNT, std::to_string(dto.daemon.service_count)},
            {PRISM_MCP_VAR_APP_COUNT, std::to_string(dto.installed_apps.size())},
        };
        return formatter_.Ok(McpToolType::GetOverview, nlohmann::json(dto), outputs.ok || daemon_ok,
                             vars);
    }

    McpToolResult ListServices(const nlohmann::json &args)
    {
        const auto listed =
            bridge_.CallService(svc::ServiceId::Broker,
                                static_cast<std::uint32_t>(svc::BrokerMethod::ListServices), {});
        if (!listed.transport_ok || listed.status != svc::Status::Ok) {
            return errors_.BuildFromService(McpToolType::ListServices, listed.status,
                                            listed.detail);
        }

        const bool include_methods = GetBoolArg(args, PRISM_MCP_ARG_INCLUDE_METHODS, true);
        ServiceListResultDto dto;

        if (listed.payload.contains(PRISM_MCP_KEY_SERVICES) &&
            listed.payload[PRISM_MCP_KEY_SERVICES].is_array()) {
            for (const auto &entry : listed.payload[PRISM_MCP_KEY_SERVICES]) {
                if (!include_methods || !entry.contains(PRISM_MCP_KEY_SERVICE_ID)) {
                    dto.services.push_back(entry);
                    continue;
                }

                svc::BrokerDescribeRequestDto req;
                req.service_id = entry[PRISM_MCP_KEY_SERVICE_ID].get<std::uint32_t>();
                const auto desc = bridge_.CallService(
                    svc::ServiceId::Broker,
                    static_cast<std::uint32_t>(svc::BrokerMethod::DescribeService),
                    nlohmann::json(req));
                dto.services.push_back(
                    (desc.transport_ok && desc.status == svc::Status::Ok) ? desc.payload : entry);
            }
        }

        return formatter_.Ok(McpToolType::ListServices, nlohmann::json(dto), true,
                             {{PRISM_MCP_VAR_SERVICE_COUNT, std::to_string(dto.services.size())}});
    }

    McpToolResult GetWindowTree(const nlohmann::json &)
    {
        const auto outputs = bridge_.QueryWm(WmCommand::GetOutputs);
        const auto tree = bridge_.QueryWm(WmCommand::GetTree);
        if (!tree.ok) {
            return errors_.Build(McpToolType::GetWindowTree, McpErrorCode::WmUnavailable,
                                 tree.error);
        }

        const WindowTreeResultDto dto{outputs.data, tree.data};
        return formatter_.Ok(McpToolType::GetWindowTree, nlohmann::json(dto), true);
    }

    McpToolResult SystemInfo(const nlohmann::json &)
    {
        const auto info = bridge_.CallService(
            svc::ServiceId::System, static_cast<std::uint32_t>(svc::SystemMethod::GetInfo), {});
        if (!info.transport_ok || info.status != svc::Status::Ok) {
            return errors_.BuildFromService(McpToolType::SystemInfo, info.status, info.detail);
        }

        const auto telemetry =
            bridge_.CallService(svc::ServiceId::System,
                                static_cast<std::uint32_t>(svc::SystemMethod::GetTelemetry), {});
        const SystemInfoResultDto dto{
            info.payload,
            telemetry.status == svc::Status::Ok ? telemetry.payload : nlohmann::json::object(),
        };
        return formatter_.Ok(McpToolType::SystemInfo, nlohmann::json(dto), true);
    }

    McpToolResult LaunchApp(const nlohmann::json &args)
    {
        const auto app_id = GetStringArg(args, PRISM_MCP_ARG_APP_ID);
        if (!app_id || app_id->empty()) {
            return errors_.Build(McpToolType::LaunchApp, McpErrorCode::InvalidArgument,
                                 "Missing required parameter 'app_id'");
        }

        const bool new_instance = GetBoolArg(args, PRISM_MCP_ARG_NEW_INSTANCE, false);
        const auto launched = bridge_.LaunchApp(*app_id, new_instance);
        if (!launched.ok) {
            return errors_.Build(McpToolType::LaunchApp, McpErrorCode::LaunchFailed,
                                 launched.detail, {{PRISM_MCP_VAR_APP_ID, *app_id}});
        }

        const auto tree = bridge_.QueryWm(WmCommand::GetTree);
        const LaunchAppResultDto dto{
            *app_id,
            launched.instance_id,
            launched.pid,
            launched.milestone,
            launched.launch_ms,
            launched.detail,
            tree.ok ? tree.data : nlohmann::json::object(),
        };

        const TemplateVars vars = {
            {PRISM_MCP_VAR_APP_ID, *app_id},
            {PRISM_MCP_VAR_INSTANCE_ID, std::to_string(launched.instance_id)},
            {PRISM_MCP_VAR_PID, std::to_string(launched.pid)},
            {PRISM_MCP_VAR_MILESTONE, launched.milestone},
        };
        return formatter_.Ok(McpToolType::LaunchApp, nlohmann::json(dto), launched.verified, vars);
    }

    McpToolResult ExecuteThemeControl(const WindowControlOpSpec &spec, const std::string &value)
    {
        std::string_view theme_id;
        std::string_view color_scheme;
        switch (spec.op) {
        case WindowControlOp::GetTheme:
            break;
        case WindowControlOp::SetTheme:
            theme_id = value;
            break;
        case WindowControlOp::SetColorScheme:
            color_scheme = value;
            break;
        default:
            return errors_.Build(McpToolType::WindowControl, McpErrorCode::InternalError,
                                 "Invalid theme control op");
        }

        const auto res = bridge_.QueryOrSetTheme(theme_id, color_scheme);
        if (!res.ok) {
            return errors_.Build(McpToolType::WindowControl, McpErrorCode::ThemeRejected,
                                 res.detail);
        }

        const ThemeControlResultDto dto{res.status, res.generation, res.id, res.name,
                                        res.color_scheme};
        const std::string cmd =
            value.empty() ? std::string(spec.name) : (std::string(spec.name) + " " + value);
        return formatter_.Ok(McpToolType::WindowControl, nlohmann::json(dto), true,
                             {{PRISM_MCP_VAR_COMMAND, cmd}});
    }

    McpToolResult ExecuteWmDirectControl(const WindowControlOpSpec &spec, const std::string &value)
    {
        const auto wm_res = bridge_.QueryWm(spec.wm_command, value);
        if (!wm_res.ok) {
            return errors_.Build(McpToolType::WindowControl, McpErrorCode::WmCommandFailed,
                                 wm_res.error);
        }

        const std::string_view cmd_name = WmCommandName(spec.wm_command);
        const std::string cmd =
            value.empty() ? std::string(cmd_name) : (std::string(cmd_name) + " " + value);
        const WmCommandResultDto dto{cmd, wm_res.data};
        return formatter_.Ok(McpToolType::WindowControl, nlohmann::json(dto), true,
                             {{PRISM_MCP_VAR_COMMAND, cmd}});
    }

    McpToolResult WindowControl(const nlohmann::json &args)
    {
        const auto op_str = GetStringArg(args, PRISM_MCP_ARG_OP);
        if (!op_str || op_str->empty()) {
            return errors_.Build(McpToolType::WindowControl, McpErrorCode::InvalidArgument,
                                 "Missing required parameter 'op'");
        }

        const auto *spec = FindWindowControlOp(*op_str);
        if (!spec) {
            return errors_.Build(McpToolType::WindowControl, McpErrorCode::InvalidArgument,
                                 "Unsupported op '" + *op_str + "'");
        }

        const std::string value = GetStringArg(args, PRISM_MCP_ARG_VALUE).value_or("");
        if (spec->requires_value && value.empty()) {
            return errors_.Build(McpToolType::WindowControl, McpErrorCode::InvalidArgument,
                                 "Operation '" + std::string(spec->name) +
                                     "' requires non-empty 'value'");
        }

        switch (spec->category) {
        case WindowControlCategory::Theme:
            return ExecuteThemeControl(*spec, value);
        case WindowControlCategory::WmDirect:
            return ExecuteWmDirectControl(*spec, value);
        }

        return errors_.Build(McpToolType::WindowControl, McpErrorCode::InternalError,
                             "Unhandled window control category");
    }

    McpToolResult SettingsGet(const nlohmann::json &args)
    {
        const auto key = GetStringArg(args, PRISM_MCP_ARG_KEY);
        if (!key || key->empty()) {
            return errors_.Build(McpToolType::SettingsGet, McpErrorCode::InvalidArgument,
                                 "Missing required parameter 'key'");
        }

        const svc::SettingsKeyRequestDto req{*key};
        const auto res = bridge_.CallService(svc::ServiceId::Settings,
                                             static_cast<std::uint32_t>(svc::SettingsMethod::Get),
                                             nlohmann::json(req));
        if (!res.transport_ok || res.status != svc::Status::Ok) {
            return errors_.BuildFromService(McpToolType::SettingsGet, res.status, res.detail);
        }

        const bool found = res.payload.value(PRISM_MCP_KEY_FOUND, false);
        return formatter_.Ok(
            McpToolType::SettingsGet, res.payload, true,
            {{PRISM_MCP_VAR_KEY, *key},
             {PRISM_MCP_VAR_FOUND, found ? PRISM_MCP_BOOL_TRUE : PRISM_MCP_BOOL_FALSE}});
    }

    McpToolResult SettingsSet(const nlohmann::json &args)
    {
        const auto key = GetStringArg(args, PRISM_MCP_ARG_KEY);
        const auto value_json = GetStringArg(args, PRISM_MCP_ARG_VALUE_JSON);
        if (!key || key->empty() || !value_json) {
            return errors_.Build(McpToolType::SettingsSet, McpErrorCode::InvalidArgument,
                                 "Parameters 'key' and 'value_json' are required");
        }

        const svc::SettingsSetRequestDto req{*key, *value_json};
        const auto res = bridge_.CallService(svc::ServiceId::Settings,
                                             static_cast<std::uint32_t>(svc::SettingsMethod::Set),
                                             nlohmann::json(req));
        if (!res.transport_ok || res.status != svc::Status::Ok) {
            return errors_.BuildFromService(McpToolType::SettingsSet, res.status, res.detail);
        }

        const svc::SettingsKeyRequestDto verify_req{*key};
        const auto verify = bridge_.CallService(
            svc::ServiceId::Settings, static_cast<std::uint32_t>(svc::SettingsMethod::Get),
            nlohmann::json(verify_req));
        const bool verified = verify.transport_ok && verify.status == svc::Status::Ok &&
                              verify.payload.value(PRISM_MCP_KEY_FOUND, false);

        const SettingsWriteResultDto dto{res.payload, verify.payload};
        return formatter_.Ok(McpToolType::SettingsSet, nlohmann::json(dto), verified,
                             {{PRISM_MCP_VAR_KEY, *key}});
    }

    McpToolResult FsList(const nlohmann::json &args)
    {
        const std::string path =
            GetStringArg(args, PRISM_MCP_ARG_PATH).value_or(PRISM_MCP_DEFAULT_FS_PATH);
        const svc::FsPathRequestDto req{path, false};
        const auto res = bridge_.CallService(svc::ServiceId::Fs,
                                             static_cast<std::uint32_t>(svc::FsMethod::ListDir),
                                             nlohmann::json(req));
        if (!res.transport_ok || res.status != svc::Status::Ok) {
            return errors_.BuildFromService(McpToolType::FsList, res.status, res.detail);
        }

        return formatter_.Ok(McpToolType::FsList, res.payload, true, {{PRISM_MCP_VAR_PATH, path}});
    }

    McpToolResult FsRead(const nlohmann::json &args)
    {
        const auto path = GetStringArg(args, PRISM_MCP_ARG_PATH);
        if (!path || path->empty()) {
            return errors_.Build(McpToolType::FsRead, McpErrorCode::InvalidArgument,
                                 "Missing required parameter 'path'");
        }

        const svc::FsPathRequestDto req{*path, false};
        const auto res = bridge_.CallService(svc::ServiceId::Fs,
                                             static_cast<std::uint32_t>(svc::FsMethod::ReadText),
                                             nlohmann::json(req));
        if (!res.transport_ok || res.status != svc::Status::Ok) {
            return errors_.BuildFromService(McpToolType::FsRead, res.status, res.detail);
        }

        return formatter_.Ok(McpToolType::FsRead, res.payload, true, {{PRISM_MCP_VAR_PATH, *path}});
    }

    McpToolResult FsWrite(const nlohmann::json &args)
    {
        const auto path = GetStringArg(args, PRISM_MCP_ARG_PATH);
        const auto content = GetStringArg(args, PRISM_MCP_ARG_CONTENT);
        if (!path || path->empty() || !content) {
            return errors_.Build(McpToolType::FsWrite, McpErrorCode::InvalidArgument,
                                 "Parameters 'path' and 'content' are required");
        }

        const svc::FsWriteAtomicRequestDto req{*path, *content, true};
        const auto res = bridge_.CallService(svc::ServiceId::Fs,
                                             static_cast<std::uint32_t>(svc::FsMethod::WriteAtomic),
                                             nlohmann::json(req));
        if (!res.transport_ok || res.status != svc::Status::Ok) {
            return errors_.BuildFromService(McpToolType::FsWrite, res.status, res.detail);
        }

        const TemplateVars vars = {
            {PRISM_MCP_VAR_PATH, *path},
            {PRISM_MCP_VAR_BYTES_WRITTEN,
             std::to_string(res.payload.value(PRISM_MCP_KEY_BYTES_WRITTEN, std::uint64_t{0}))},
        };
        return formatter_.Ok(McpToolType::FsWrite, res.payload, true, vars);
    }

    McpToolResult LumenValidate(const nlohmann::json &args)
    {
        const auto source = GetStringArg(args, PRISM_MCP_ARG_SOURCE);
        const auto file_path = GetStringArg(args, PRISM_MCP_ARG_FILE_PATH);
        if (!source && !file_path) {
            return errors_.Build(McpToolType::LumenValidate, McpErrorCode::InvalidArgument,
                                 "Provide either 'source' or 'file_path'");
        }

        const auto checked =
            source
                ? bridge_.ValidateLumenSource(
                      *source,
                      GetStringArg(args, PRISM_MCP_ARG_URI).value_or(PRISM_MCP_DEFAULT_LUMEN_URI))
                : bridge_.ValidateLumenFile(*file_path);
        if (!checked.ok) {
            return errors_.Build(McpToolType::LumenValidate, McpErrorCode::CompileError,
                                 checked.error_message,
                                 {{PRISM_MCP_VAR_LINE, std::to_string(checked.line)},
                                  {PRISM_MCP_VAR_COLUMN, std::to_string(checked.column)}});
        }

        const LumenValidateResultDto dto{checked.report, checked.slots, checked.actions};
        return formatter_.Ok(McpToolType::LumenValidate, nlohmann::json(dto), true);
    }

    McpToolResult InspectAppUi(const nlohmann::json &args)
    {
        const auto instance_id = GetU64Arg(args, PRISM_MCP_ARG_INSTANCE_ID);
        const std::string app_id = GetStringArg(args, PRISM_MCP_ARG_APP_ID).value_or("");
        if (!instance_id && app_id.empty()) {
            return errors_.Build(McpToolType::InspectAppUi, McpErrorCode::InvalidArgument,
                                 "Provide either 'instance_id' or 'app_id'");
        }

        const auto inspected = bridge_.InspectAppUi(instance_id, app_id);
        if (!inspected.ok) {
            return errors_.Build(McpToolType::InspectAppUi, McpErrorCode::AppInspectUnavailable,
                                 inspected.error);
        }

        const TemplateVars vars = {
            {PRISM_MCP_VAR_APP_ID, inspected.snapshot.app_id},
            {PRISM_MCP_VAR_INSTANCE_ID, std::to_string(inspected.snapshot.instance_id)},
            {PRISM_MCP_VAR_NODE_COUNT, std::to_string(inspected.snapshot.semantic_nodes.size())},
            {PRISM_MCP_VAR_SLOT_COUNT, std::to_string(inspected.snapshot.slots.size())},
            {PRISM_MCP_VAR_ACTION_COUNT, std::to_string(inspected.snapshot.actions.size())},
            {PRISM_MCP_VAR_STATE_REV, std::to_string(inspected.snapshot.state_revision)},
        };
        return formatter_.Ok(McpToolType::InspectAppUi, nlohmann::json(inspected.snapshot), true,
                             vars);
    }

    McpToolResult InvokeAppAction(const nlohmann::json &args)
    {
        const auto instance_id = GetU64Arg(args, PRISM_MCP_ARG_INSTANCE_ID);
        const std::string app_id = GetStringArg(args, PRISM_MCP_ARG_APP_ID).value_or("");
        const auto action = GetStringArg(args, PRISM_MCP_ARG_ACTION);
        if ((!instance_id && app_id.empty()) || !action || action->empty()) {
            return errors_.Build(McpToolType::InvokeAppAction, McpErrorCode::InvalidArgument,
                                 "Provide 'action' plus either 'instance_id' or 'app_id'");
        }

        std::vector<lumen::HostActionArgDto> wire_args;
        std::string parse_err;
        if (!ParseWireActionArgs(args, wire_args, parse_err)) {
            return errors_.Build(McpToolType::InvokeAppAction, McpErrorCode::InvalidArgument,
                                 std::move(parse_err));
        }

        const auto invoked = bridge_.InvokeAppAction(instance_id, app_id, *action, wire_args);
        if (!invoked.ok) {
            const McpErrorCode code = invoked.host_reachable ? McpErrorCode::ActionFailed
                                                             : McpErrorCode::AppInspectUnavailable;
            return errors_.Build(McpToolType::InvokeAppAction, code, invoked.error,
                                 {{PRISM_MCP_VAR_ACTION, *action}});
        }

        const bool changed = invoked.snapshot.state_revision != invoked.before_revision;
        const InvokeAppActionResultDto dto{
            invoked.snapshot.app_id, invoked.snapshot.instance_id,    *action,
            invoked.before_revision, invoked.snapshot.state_revision, changed,
            invoked.snapshot,
        };
        const TemplateVars vars = {
            {PRISM_MCP_VAR_APP_ID, dto.app_id},
            {PRISM_MCP_VAR_INSTANCE_ID, std::to_string(dto.instance_id)},
            {PRISM_MCP_VAR_ACTION, *action},
            {PRISM_MCP_VAR_STATE_REV, std::to_string(dto.after_revision)},
        };
        return formatter_.Ok(McpToolType::InvokeAppAction, nlohmann::json(dto), true, vars);
    }

    McpToolResult CallService(const nlohmann::json &args)
    {
        const auto svc_id = GetU32Arg(args, PRISM_MCP_ARG_SERVICE_ID);
        const auto method_id = GetU32Arg(args, PRISM_MCP_ARG_METHOD_ID);
        if (!svc_id || !method_id) {
            return errors_.Build(McpToolType::CallService, McpErrorCode::InvalidArgument,
                                 "Integer parameters 'service_id' and 'method_id' are required");
        }

        const nlohmann::json payload = (args.is_object() && args.contains(PRISM_MCP_ARG_PAYLOAD))
                                           ? args.at(PRISM_MCP_ARG_PAYLOAD)
                                           : nlohmann::json::object();

        const auto res =
            bridge_.CallService(static_cast<svc::ServiceId>(*svc_id), *method_id, payload);
        if (!res.transport_ok || res.status != svc::Status::Ok) {
            return errors_.BuildFromService(McpToolType::CallService, res.status, res.detail);
        }

        return formatter_.Ok(McpToolType::CallService, res.payload, true,
                             {{PRISM_MCP_VAR_SERVICE_ID, std::to_string(*svc_id)},
                              {PRISM_MCP_VAR_METHOD_ID, std::to_string(*method_id)}});
    }

    PrismBridge &bridge_;
    const McpCatalog &catalog_;
    const McpErrorBuilder &errors_;
    const McpResponseFormatter &formatter_;
};

} // namespace

McpToolExecutor::McpToolExecutor(PrismBridge &bridge, const McpCatalog &catalog)
    : bridge_(bridge), catalog_(catalog), errors_(catalog, bridge.Config().app_id),
      formatter_(catalog)
{
}

McpToolResult McpToolExecutor::Execute(McpToolType tool, const nlohmann::json &arguments)
{
    ToolHandlers handlers(bridge_, catalog_, errors_, formatter_);
    return handlers.Dispatch(tool, arguments);
}

McpToolResult McpToolExecutor::Execute(std::string_view tool_name, const nlohmann::json &arguments)
{
    const auto parsed = ParseToolType(tool_name);
    if (!parsed) {
        return errors_.Build(tool_name, McpErrorCode::UnknownTool, std::string(tool_name));
    }

    return Execute(*parsed, arguments);
}

} // namespace prism::mcp
