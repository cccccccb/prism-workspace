#include "prism/svc/protocol.hpp"

#include <array>
#include <utility>

namespace prism::svc {

namespace {

constexpr std::array<std::pair<Status, std::string_view>, 10> kStatusNames = {{
    {Status::Ok, "ok"},
    {Status::InvalidArgument, "invalid_argument"},
    {Status::PermissionDenied, "permission_denied"},
    {Status::RequiresConfirmation, "requires_confirmation"},
    {Status::NotFound, "not_found"},
    {Status::Busy, "busy"},
    {Status::Timeout, "timeout"},
    {Status::Cancelled, "cancelled"},
    {Status::Unavailable, "unavailable"},
    {Status::InternalError, "internal_error"},
}};

constexpr std::array<std::pair<RiskLevel, std::string_view>, 3> kRiskNames = {{
    {RiskLevel::Low, "low"},
    {RiskLevel::Medium, "medium"},
    {RiskLevel::High, "high"},
}};

constexpr std::array<std::pair<CallMode, std::string_view>, 3> kCallModeNames = {{
    {CallMode::Unary, "unary"},
    {CallMode::ServerStream, "server_stream"},
    {CallMode::EventTopic, "event_topic"},
}};

constexpr std::array<std::pair<ServiceId, std::string_view>, 15> kServiceNames = {{
    {ServiceId::Broker, "prism.broker"},
    {ServiceId::Settings, "prism.settings"},
    {ServiceId::Fs, "prism.fs"},
    {ServiceId::System, "prism.system"},
    {ServiceId::Apps, "prism.apps"},
    {ServiceId::Net, "prism.net"},
    {ServiceId::Audio, "prism.audio"},
    {ServiceId::Media, "prism.media"},
    {ServiceId::Notify, "prism.notify"},
    {ServiceId::Clipboard, "prism.clipboard"},
    {ServiceId::Assets, "prism.assets"},
    {ServiceId::Semantic, "prism.semantic"},
    {ServiceId::Mcp, "prism.mcp"},
    {ServiceId::Memory, "prism.memory"},
    {ServiceId::FileChooser, "prism.file_chooser"},
}};

static void WriteU16Le(std::uint8_t *dst, std::uint16_t val) noexcept
{
    dst[0] = static_cast<std::uint8_t>(val & 0xFFu);
    dst[1] = static_cast<std::uint8_t>((val >> 8u) & 0xFFu);
}

static void WriteU32Le(std::uint8_t *dst, std::uint32_t val) noexcept
{
    dst[0] = static_cast<std::uint8_t>(val & 0xFFu);
    dst[1] = static_cast<std::uint8_t>((val >> 8u) & 0xFFu);
    dst[2] = static_cast<std::uint8_t>((val >> 16u) & 0xFFu);
    dst[3] = static_cast<std::uint8_t>((val >> 24u) & 0xFFu);
}

static void WriteU64Le(std::uint8_t *dst, std::uint64_t val) noexcept
{
    for (std::size_t i = 0; i < 8; ++i) {
        dst[i] = static_cast<std::uint8_t>((val >> (i * 8u)) & 0xFFu);
    }
}

static std::uint16_t ReadU16Le(const std::uint8_t *src) noexcept
{
    return static_cast<std::uint16_t>(src[0]) | (static_cast<std::uint16_t>(src[1]) << 8u);
}

static std::uint32_t ReadU32Le(const std::uint8_t *src) noexcept
{
    return static_cast<std::uint32_t>(src[0]) | (static_cast<std::uint32_t>(src[1]) << 8u) |
           (static_cast<std::uint32_t>(src[2]) << 16u) |
           (static_cast<std::uint32_t>(src[3]) << 24u);
}

static std::uint64_t ReadU64Le(const std::uint8_t *src) noexcept
{
    std::uint64_t out = 0;
    for (std::size_t i = 0; i < 8; ++i) {
        out |= static_cast<std::uint64_t>(src[i]) << (i * 8u);
    }
    return out;
}

template <typename KeyT, std::size_t N>
static std::string_view LookupName(const std::array<std::pair<KeyT, std::string_view>, N> &table,
                                   KeyT key, std::string_view fallback) noexcept
{
    for (const auto &[k, name] : table) {
        if (k == key) {
            return name;
        }
    }
    return fallback;
}

} // namespace

std::string_view StatusName(Status status) noexcept
{
    return LookupName(kStatusNames, status, "unknown");
}

std::string_view RiskLevelName(RiskLevel risk) noexcept
{
    return LookupName(kRiskNames, risk, "high");
}

std::string_view CallModeName(CallMode mode) noexcept
{
    return LookupName(kCallModeNames, mode, "unary");
}

std::string_view ServiceName(ServiceId id) noexcept
{
    return LookupName(kServiceNames, id, "prism.unknown");
}

void EncodeFrameHeader(const FrameHeader &header, std::span<std::uint8_t, 32> out) noexcept
{
    WriteU32Le(out.data() + 0, header.magic);
    WriteU16Le(out.data() + 4, header.version);
    out[6] = header.msg_type;
    out[7] = header.flags;
    WriteU64Le(out.data() + 8, header.req_id);
    WriteU32Le(out.data() + 16, header.service_id);
    WriteU32Le(out.data() + 20, header.method_id);
    WriteU32Le(out.data() + 24, header.status_code);
    WriteU32Le(out.data() + 28, header.payload_len);
}

bool DecodeFrameHeader(std::span<const std::uint8_t, 32> in, FrameHeader &out) noexcept
{
    FrameHeader decoded;
    decoded.magic = ReadU32Le(in.data() + 0);
    decoded.version = ReadU16Le(in.data() + 4);
    decoded.msg_type = in[6];
    decoded.flags = in[7];
    decoded.req_id = ReadU64Le(in.data() + 8);
    decoded.service_id = ReadU32Le(in.data() + 16);
    decoded.method_id = ReadU32Le(in.data() + 20);
    decoded.status_code = ReadU32Le(in.data() + 24);
    decoded.payload_len = ReadU32Le(in.data() + 28);

    if (decoded.magic != PRISM_SVC_WIRE_MAGIC || decoded.version != PRISM_SVC_WIRE_VERSION) {
        return false;
    }

    if (decoded.payload_len > PRISM_SVC_MAX_PAYLOAD_BYTES) {
        return false;
    }

    if (decoded.msg_type < static_cast<std::uint8_t>(MsgType::Call) ||
        decoded.msg_type > static_cast<std::uint8_t>(MsgType::Event)) {
        return false;
    }

    out = decoded;
    return true;
}

} // namespace prism::svc
