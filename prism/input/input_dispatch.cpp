#include "input_server_p.hpp"

#include "prism/mcp/ai_presence.hpp"
#include "prism/mcp/provider_dto.hpp"

#include <chrono>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace prism::input {

namespace {

constexpr std::uint64_t kClipboardReadDeadlineNs = 1000000000ULL;
constexpr int kOverviewConnectTimeoutMs = 300;

constexpr std::string_view kToolPointer = "prism_input_pointer";
constexpr std::string_view kToolKeyboard = "prism_input_keyboard";
constexpr std::string_view kToolClipboardGet = "prism_clipboard_get";
constexpr std::string_view kToolClipboardSet = "prism_clipboard_set";

constexpr std::string_view kErrInvalidArgument = "invalid_argument";
constexpr std::string_view kErrInputFailed = "input_failed";
constexpr std::string_view kErrClipboardFailed = "clipboard_failed";
constexpr std::string_view kErrUnknownTool = "unknown_tool";

struct PointerResultDto {
    std::string op;
    std::int32_t x{0};
    std::int32_t y{0};
    std::string button;
    double scroll_dx{0.0};
    double scroll_dy{0.0};
};

struct KeyboardResultDto {
    std::string op;
    std::size_t events_sent{0};
    std::string key;
    std::vector<std::string> modifiers;
};

struct ClipboardGetResultDto {
    bool has_selection{false};
    std::string mime_type;
    std::string text;
    std::size_t bytes{0};
};

struct ClipboardSetResultDto {
    std::string mime_type;
    std::size_t bytes{0};
};

struct InputOverviewDto {
    bool connected{false};
    bool has_keyboard{false};
    bool has_pointer{false};
    bool has_clipboard{false};
    bool clipboard_owned{false};
    std::uint32_t output_width{0};
    std::uint32_t output_height{0};
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(PointerResultDto, op, x, y, button, scroll_dx, scroll_dy)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(KeyboardResultDto, op, events_sent, key, modifiers)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(ClipboardGetResultDto, has_selection, mime_type, text, bytes)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(ClipboardSetResultDto, mime_type, bytes)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(InputOverviewDto, connected, has_keyboard, has_pointer,
                                   has_clipboard, clipboard_owned, output_width, output_height)

std::uint64_t NowNs() noexcept
{
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(InputClock::now().time_since_epoch())
            .count());
}

std::optional<PointerOp> ParsePointerOp(std::string_view raw) noexcept
{
    if (raw == "move") {
        return PointerOp::Move;
    }
    if (raw == "click") {
        return PointerOp::Click;
    }
    if (raw == "double_click") {
        return PointerOp::DoubleClick;
    }
    if (raw == "down") {
        return PointerOp::Down;
    }
    if (raw == "up") {
        return PointerOp::Up;
    }
    if (raw == "scroll") {
        return PointerOp::Scroll;
    }
    return std::nullopt;
}

std::optional<PointerButton> ParsePointerButton(std::string_view raw) noexcept
{
    if (raw.empty() || raw == "left") {
        return PointerButton::Left;
    }
    if (raw == "right") {
        return PointerButton::Right;
    }
    if (raw == "middle") {
        return PointerButton::Middle;
    }
    return std::nullopt;
}

std::optional<KeyboardOp> ParseKeyboardOp(std::string_view raw) noexcept
{
    if (raw == "type_text") {
        return KeyboardOp::TypeText;
    }
    if (raw == "key") {
        return KeyboardOp::Key;
    }
    if (raw == "shortcut") {
        return KeyboardOp::Shortcut;
    }
    return std::nullopt;
}

std::int32_t GetJsonI32(const nlohmann::json &obj, std::string_view key, std::int32_t fallback)
{
    const std::string k(key);
    if (!obj.is_object() || !obj.contains(k) || !obj.at(k).is_number_integer()) {
        return fallback;
    }
    return obj.at(k).get<std::int32_t>();
}

double GetJsonDouble(const nlohmann::json &obj, std::string_view key, double fallback)
{
    const std::string k(key);
    if (!obj.is_object() || !obj.contains(k) || !obj.at(k).is_number()) {
        return fallback;
    }
    return obj.at(k).get<double>();
}

bool ExtractModifiers(const nlohmann::json &args, std::vector<std::string> &out, std::string &error)
{
    out.clear();
    if (!args.is_object() || !args.contains("modifiers")) {
        return true;
    }
    const auto &raw = args.at("modifiers");
    if (!raw.is_array()) {
        error = "Parameter 'modifiers' must be an array of strings";
        return false;
    }
    for (const auto &item : raw) {
        if (!item.is_string()) {
            error = "Each element of 'modifiers' must be a string";
            return false;
        }
        out.push_back(item.get<std::string>());
    }
    return true;
}

} // namespace

void InputServer::CompleteClipboardRead(ClientSlot &slot, bool has_selection, std::string mime,
                                        std::string text)
{
    slot.CloseClipboardPipe();
    const std::size_t bytes = text.size();
    const ClipboardGetResultDto dto{has_selection, std::move(mime), std::move(text), bytes};
    BeginWriteJson(slot, nlohmann::json(mcp::MakeProviderOk(
                             nlohmann::json(dto), true,
                             {{"has_selection", dto.has_selection ? "true" : "false"},
                              {"bytes", std::to_string(dto.bytes)},
                              {"mime_type", dto.mime_type.empty() ? "none" : dto.mime_type}})));
}

void InputServer::DispatchRequestLine(ClientSlot &slot, std::string_view raw_line)
{
    const auto parsed = nlohmann::json::parse(raw_line, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
        BeginWriteJson(slot, nlohmann::json(mcp::MakeProviderError(std::string(kErrInvalidArgument),
                                                                   "Malformed request JSON")));
        return;
    }

    const std::string op = mcp::GetJsonString(parsed, "op").value_or("");
    if (op == mcp::kProviderOpInvoke) {
        HandleMcpInvoke(slot, parsed);
        return;
    }
    if (op == mcp::kProviderOpOverview) {
        HandleMcpOverview(slot);
        return;
    }

    BeginWriteJson(slot, nlohmann::json(mcp::MakeProviderError(std::string(kErrInvalidArgument),
                                                               "Unsupported op '" + op + "'")));
}

void InputServer::HandleMcpOverview(ClientSlot &slot)
{
    (void)driver_.EnsureConnected(kOverviewConnectTimeoutMs, nullptr);
    const InputStatusInfo st = driver_.Status();
    const InputOverviewDto dto{
        st.connected,       st.has_keyboard, st.has_pointer,   st.has_clipboard,
        st.clipboard_owned, st.output_width, st.output_height,
    };

    mcp::ProviderOverviewReplyDto reply;
    reply.ok = st.connected;
    reply.fragment = {{"input", nlohmann::json(dto)}};
    reply.summary_vars = {{"input_state", st.connected ? "connected" : "offline"}};
    BeginWriteJson(slot, nlohmann::json(reply));
}

void InputServer::HandleMcpInvoke(ClientSlot &slot, const nlohmann::json &parsed)
{
    mcp::ProviderInvokeRequestDto inv;
    try {
        inv = parsed.get<mcp::ProviderInvokeRequestDto>();
    } catch (const std::exception &error) {
        BeginWriteJson(slot, nlohmann::json(mcp::MakeProviderError(std::string(kErrInvalidArgument),
                                                                   error.what())));
        return;
    }

    const nlohmann::json &args = inv.arguments;
    if (inv.tool == kToolPointer) {
        const std::string op_str = mcp::GetJsonString(args, "op").value_or("");
        const auto op = ParsePointerOp(op_str);
        if (!op) {
            BeginWriteJson(slot, nlohmann::json(mcp::MakeProviderError(
                                     std::string(kErrInvalidArgument),
                                     "Unsupported pointer op '" + op_str + "'")));
            return;
        }
        const std::string btn_str = mcp::GetJsonString(args, "button").value_or("left");
        const auto button = ParsePointerButton(btn_str);
        if (!button) {
            BeginWriteJson(slot, nlohmann::json(mcp::MakeProviderError(
                                     std::string(kErrInvalidArgument),
                                     "Unsupported pointer button '" + btn_str + "'")));
            return;
        }

        const std::int32_t x = GetJsonI32(args, "x", -1);
        const std::int32_t y = GetJsonI32(args, "y", -1);
        const double scroll_dx = GetJsonDouble(args, "scroll_dx", 0.0);
        const double scroll_dy = GetJsonDouble(args, "scroll_dy", 0.0);
        if (*op == PointerOp::Move && (x < 0 || y < 0)) {
            BeginWriteJson(slot, nlohmann::json(mcp::MakeProviderError(
                                     std::string(kErrInvalidArgument),
                                     "op='move' requires non-negative integer 'x' and 'y'")));
            return;
        }

        std::string diag;
        if (!driver_.PerformPointer(*op, x, y, *button, scroll_dx, scroll_dy, &diag)) {
            BeginWriteJson(slot, nlohmann::json(mcp::MakeProviderError(std::string(kErrInputFailed),
                                                                       std::move(diag))));
            return;
        }

        if (*op != PointerOp::Move) {
            mcp::PulseAiHighlight("focused", "Pointer_" + op_str, 1800);
        }

        const PointerResultDto dto{op_str, x, y, btn_str, scroll_dx, scroll_dy};
        BeginWriteJson(slot, nlohmann::json(mcp::MakeProviderOk(nlohmann::json(dto), true,
                                                                {{"op", op_str},
                                                                 {"x", std::to_string(x)},
                                                                 {"y", std::to_string(y)},
                                                                 {"button", btn_str}})));
        return;
    }

    if (inv.tool == kToolKeyboard) {
        const std::string op_str = mcp::GetJsonString(args, "op").value_or("");
        const auto op = ParseKeyboardOp(op_str);
        if (!op) {
            BeginWriteJson(slot, nlohmann::json(mcp::MakeProviderError(
                                     std::string(kErrInvalidArgument),
                                     "Unsupported keyboard op '" + op_str + "'")));
            return;
        }
        std::vector<std::string> modifiers;
        std::string mod_err;
        if (!ExtractModifiers(args, modifiers, mod_err)) {
            BeginWriteJson(slot, nlohmann::json(mcp::MakeProviderError(
                                     std::string(kErrInvalidArgument), std::move(mod_err))));
            return;
        }

        const std::string text = mcp::GetJsonString(args, "text").value_or("");
        const std::string key = mcp::GetJsonString(args, "key").value_or("");
        std::size_t events_sent = 0;
        std::string diag;
        if (!driver_.PerformKeyboard(*op, text, key, modifiers, events_sent, &diag)) {
            BeginWriteJson(slot, nlohmann::json(mcp::MakeProviderError(std::string(kErrInputFailed),
                                                                       std::move(diag))));
            return;
        }

        mcp::PulseAiHighlight("focused", key.empty() ? "Typing" : ("Key_" + key), 1800);

        const KeyboardResultDto dto{op_str, events_sent, key, modifiers};
        BeginWriteJson(
            slot,
            nlohmann::json(mcp::MakeProviderOk(
                nlohmann::json(dto), true,
                {{"op", op_str}, {"events_sent", std::to_string(events_sent)}, {"key", key}})));
        return;
    }

    if (inv.tool == kToolClipboardGet) {
        const std::string preferred = mcp::GetJsonString(args, "mime_type").value_or("");
        ClipboardReadStart start = driver_.BeginReadClipboard(preferred);
        if (!start.ok) {
            BeginWriteJson(slot, nlohmann::json(mcp::MakeProviderError(
                                     std::string(kErrClipboardFailed), std::move(start.error))));
            return;
        }
        if (start.immediate) {
            CompleteClipboardRead(slot, start.has_selection, std::move(start.mime_type),
                                  std::move(start.text));
            return;
        }

        const std::uint64_t now_ns = NowNs();
        slot.clip_pipe_fd = start.pipe_read_fd;
        slot.clip_mime = std::move(start.mime_type);
        slot.clip_buf.clear();
        slot.clip_deadline_ns = now_ns + kClipboardReadDeadlineNs;
        slot.phase = ClientPhase::PendingClipboardRead;
        ProcessClipboardPipeRead(slot, now_ns);
        return;
    }

    if (inv.tool == kToolClipboardSet) {
        const auto text = mcp::GetJsonString(args, "text");
        if (!text) {
            BeginWriteJson(slot,
                           nlohmann::json(mcp::MakeProviderError(std::string(kErrInvalidArgument),
                                                                 "Parameter 'text' is required")));
            return;
        }
        const std::string mime =
            mcp::GetJsonString(args, "mime_type").value_or("text/plain;charset=utf-8");
        std::string diag;
        if (!driver_.WriteClipboard(*text, mime, &diag)) {
            BeginWriteJson(slot, nlohmann::json(mcp::MakeProviderError(
                                     std::string(kErrClipboardFailed), std::move(diag))));
            return;
        }

        const ClipboardSetResultDto dto{mime, text->size()};
        BeginWriteJson(slot, nlohmann::json(mcp::MakeProviderOk(
                                 nlohmann::json(dto), true,
                                 {{"bytes", std::to_string(dto.bytes)}, {"mime_type", mime}})));
        return;
    }

    BeginWriteJson(slot,
                   nlohmann::json(mcp::MakeProviderError(std::string(kErrUnknownTool), inv.tool)));
}

} // namespace prism::input
