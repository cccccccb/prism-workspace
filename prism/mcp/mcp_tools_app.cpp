#include "mcp_tools_p.hpp"

#include <string>
#include <utility>
#include <vector>

namespace prism::mcp {

namespace {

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

} // namespace

McpToolResult ToolHandlers::LumenValidate(const nlohmann::json &args)
{
    const auto source = GetStringArg(args, PRISM_MCP_ARG_SOURCE);
    const auto file_path = GetStringArg(args, PRISM_MCP_ARG_FILE_PATH);
    if (!source && !file_path) {
        return errors_.Build(McpToolType::LumenValidate, McpErrorCode::InvalidArgument,
                             "Provide either 'source' or 'file_path'");
    }

    const auto checked =
        source ? bridge_.ValidateLumenSource(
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

McpToolResult ToolHandlers::LumenHotReload(const nlohmann::json &args)
{
    const auto instance_id = GetU64Arg(args, PRISM_MCP_ARG_INSTANCE_ID);
    const std::string app_id = GetStringArg(args, PRISM_MCP_ARG_APP_ID).value_or("");
    if (!instance_id && app_id.empty()) {
        return errors_.Build(McpToolType::LumenHotReload, McpErrorCode::InvalidArgument,
                             "Provide either 'instance_id' or 'app_id'");
    }

    const std::string source = GetStringArg(args, PRISM_MCP_ARG_SOURCE).value_or("");
    const std::string file_path = GetStringArg(args, PRISM_MCP_ARG_FILE_PATH).value_or("");
    if (source.empty() == file_path.empty()) {
        return errors_.Build(McpToolType::LumenHotReload, McpErrorCode::InvalidArgument,
                             "Provide exactly one non-empty 'source' or 'file_path'");
    }

    const std::string uri =
        GetStringArg(args, PRISM_MCP_ARG_URI).value_or(PRISM_MCP_DEFAULT_LUMEN_URI);
    const auto reloaded = bridge_.HotReloadAppUi(instance_id, app_id, source, uri, file_path);
    if (!reloaded.ok) {
        const McpErrorCode code = reloaded.host_reachable ? McpErrorCode::HotReloadFailed
                                                          : McpErrorCode::AppInspectUnavailable;
        return errors_.Build(McpToolType::LumenHotReload, code, reloaded.error);
    }

    const bool gen_advanced = reloaded.snapshot.ir_generation > reloaded.before_ir_generation;
    const LumenHotReloadResultDto dto{
        reloaded.snapshot.app_id,
        reloaded.snapshot.instance_id,
        reloaded.before_ir_generation,
        reloaded.snapshot.ir_generation,
        gen_advanced,
        reloaded.snapshot,
    };
    const TemplateVars vars = {
        {PRISM_MCP_VAR_APP_ID, dto.app_id},
        {PRISM_MCP_VAR_INSTANCE_ID, std::to_string(dto.instance_id)},
        {PRISM_MCP_VAR_IR_GEN, std::to_string(dto.after_ir_generation)},
        {PRISM_MCP_VAR_STATE_REV, std::to_string(dto.snapshot.state_revision)},
    };
    return formatter_.Ok(McpToolType::LumenHotReload, nlohmann::json(dto), gen_advanced, vars);
}

McpToolResult ToolHandlers::InspectAppUi(const nlohmann::json &args)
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
    return formatter_.Ok(McpToolType::InspectAppUi, nlohmann::json(inspected.snapshot), true, vars);
}

McpToolResult ToolHandlers::InvokeAppAction(const nlohmann::json &args)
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

McpToolResult ToolHandlers::CaptureScreenshot(const nlohmann::json &args)
{
    const std::string output_name = GetStringArg(args, PRISM_MCP_ARG_OUTPUT).value_or("");
    const std::string delivery_str =
        GetStringArg(args, PRISM_MCP_ARG_DELIVERY).value_or(PRISM_CAPTURE_DELIVERY_FILE);
    const auto delivery = capture::ParseCaptureDelivery(delivery_str);
    if (!delivery) {
        return errors_.Build(McpToolType::CaptureScreenshot, McpErrorCode::InvalidArgument,
                             "Unsupported delivery '" + delivery_str +
                                 "'; expected 'file', 'inline', or 'both'");
    }

    const std::string format_str =
        GetStringArg(args, PRISM_MCP_ARG_FORMAT).value_or(PRISM_CAPTURE_FORMAT_AUTO);
    const auto format = capture::ParseCaptureFormat(format_str);
    if (!format) {
        return errors_.Build(McpToolType::CaptureScreenshot, McpErrorCode::InvalidArgument,
                             "Unsupported format '" + format_str +
                                 "'; expected 'auto', 'png_fast', 'png', or 'jpeg'");
    }

    capture::CaptureRequestDto req;
    req.op = PRISM_CAPTURE_OP_CAPTURE;
    req.output = output_name;
    req.delivery = std::string(capture::CaptureDeliveryName(*delivery));
    req.format = std::string(capture::CaptureFormatName(*format));
    req.max_width = GetU32Arg(args, PRISM_MCP_ARG_MAX_WIDTH).value_or(0U);
    req.jpeg_quality = GetU32Arg(args, PRISM_MCP_ARG_JPEG_QUALITY).value_or(85U);
    req.overlay_cursor = GetBoolArg(args, PRISM_MCP_ARG_OVERLAY_CURSOR, true);

    capture::CaptureReplyDto shot = bridge_.RequestCapture(req);
    if (!shot.ok) {
        return errors_.Build(McpToolType::CaptureScreenshot, McpErrorCode::ScreenshotFailed,
                             shot.error);
    }

    const bool attached = (*delivery == capture::CaptureDelivery::Inline ||
                           *delivery == capture::CaptureDelivery::Both) &&
                          !shot.data_base64.empty();
    const ScreenshotResultDto dto{
        shot.output_name,   shot.delivery,       shot.format,       shot.file_path,
        shot.width,         shot.height,         shot.native_width, shot.native_height,
        shot.encoded_bytes, shot.capture_ms,     shot.encode_ms,    shot.total_ms,
        shot.coalesced,     shot.jpeg_available, shot.mime_type,    attached,
    };
    const TemplateVars vars = {
        {PRISM_MCP_VAR_OUTPUT_NAME, dto.output_name},
        {PRISM_MCP_VAR_DELIVERY, dto.delivery},
        {PRISM_MCP_VAR_FORMAT, dto.format},
        {PRISM_MCP_VAR_FILE_PATH, dto.file_path},
        {PRISM_MCP_VAR_WIDTH, std::to_string(dto.width)},
        {PRISM_MCP_VAR_HEIGHT, std::to_string(dto.height)},
        {PRISM_MCP_VAR_PNG_BYTES, std::to_string(dto.encoded_bytes)},
        {PRISM_MCP_VAR_CAPTURE_MS, std::to_string(dto.total_ms)},
    };

    McpToolResult result =
        formatter_.Ok(McpToolType::CaptureScreenshot, nlohmann::json(dto), true, vars);
    if (attached) {
        result.image_attachment = McpImageAttachment{dto.mime_type, std::move(shot.data_base64)};
    }

    return result;
}

} // namespace prism::mcp
