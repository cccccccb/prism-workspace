#pragma once

#include "prism/contracts/app_service.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace prism::svc {

enum class MsgType : std::uint8_t {
    Call = 1,
    Reply = 2,
    Cancel = 3,
    Subscribe = 4,
    Unsubscribe = 5,
    Event = 6,
};

enum class FrameFlags : std::uint8_t {
    None = 0u,
    JsonDto = 1u << 0,
    HasFds = 1u << 1,
    StreamMore = 1u << 2,
    ProxyEnvelope = 1u << 3,
    PeerDisconnected = 1u << 4,
};

constexpr FrameFlags operator|(FrameFlags a, FrameFlags b) noexcept
{
    return static_cast<FrameFlags>(static_cast<std::uint8_t>(a) | static_cast<std::uint8_t>(b));
}

constexpr bool HasFlag(std::uint8_t flags, FrameFlags flag) noexcept
{
    return (flags & static_cast<std::uint8_t>(flag)) != 0u;
}

enum class Status : std::uint32_t {
    Ok = PRISM_SVC_OK_V1,
    InvalidArgument = PRISM_SVC_INVALID_ARGUMENT_V1,
    PermissionDenied = PRISM_SVC_PERMISSION_DENIED_V1,
    RequiresConfirmation = PRISM_SVC_REQUIRES_CONFIRMATION_V1,
    NotFound = PRISM_SVC_NOT_FOUND_V1,
    Busy = PRISM_SVC_BUSY_V1,
    Timeout = PRISM_SVC_TIMEOUT_V1,
    Cancelled = PRISM_SVC_CANCELLED_V1,
    Unavailable = PRISM_SVC_UNAVAILABLE_V1,
    InternalError = PRISM_SVC_INTERNAL_ERROR_V1,
};

enum class RiskLevel : std::uint8_t {
    Low = 0,
    Medium = 1,
    High = 2,
};

enum class CallMode : std::uint8_t {
    Unary = 0,
    ServerStream = 1,
    EventTopic = 2,
};

// Decentralized service addressing: each service derives its stable 32-bit
// wire ServiceId at compile time from its canonical reverse-DNS name via FNV-1a.
// Zero is reserved for invalid/unset identifiers.
enum class ServiceId : std::uint32_t {};

inline constexpr ServiceId kInvalidServiceId = static_cast<ServiceId>(0u);

constexpr std::uint32_t Fnv1a32(std::string_view text) noexcept
{
    std::uint32_t hash = 2166136261u;
    for (const unsigned char ch : text) {
        hash ^= static_cast<std::uint32_t>(ch);
        hash *= 16777619u;
    }
    return hash == 0u ? 1u : hash;
}

constexpr ServiceId ServiceIdFromName(std::string_view service_name) noexcept
{
    return service_name.empty() ? kInvalidServiceId : static_cast<ServiceId>(Fnv1a32(service_name));
}

struct FrameHeader {
    std::uint32_t magic{PRISM_SVC_WIRE_MAGIC};
    std::uint16_t version{PRISM_SVC_WIRE_VERSION};
    std::uint8_t msg_type{0};
    std::uint8_t flags{0};
    std::uint64_t req_id{0};
    std::uint32_t service_id{0};
    std::uint32_t method_id{0};
    std::uint32_t status_code{0};
    std::uint32_t payload_len{0};
};

static_assert(sizeof(FrameHeader) == 32, "PrismSvc FrameHeader must remain 32 bytes");

struct Frame {
    FrameHeader header;
    std::vector<std::uint8_t> payload;
    int attached_fd{-1};
};

struct MethodDescriptor {
    std::uint32_t method_id{0};
    std::string_view name;
    std::string_view capability;
    RiskLevel risk{RiskLevel::Low};
    CallMode mode{CallMode::Unary};
    std::string_view input_schema;
    std::string_view output_schema;
    std::string_view summary;
};

struct ServiceDescriptor {
    ServiceId id{kInvalidServiceId};
    std::string_view name;
    std::string_view summary;
    bool implemented{true};
    std::span<const MethodDescriptor> methods;
};

struct OwnedMethodDescriptor {
    std::uint32_t method_id{0};
    std::string name;
    std::string capability;
    RiskLevel risk{RiskLevel::Low};
    CallMode mode{CallMode::Unary};
    std::string input_schema;
    std::string output_schema;
    std::string summary;

    MethodDescriptor AsView() const noexcept
    {
        return {method_id, name, capability, risk, mode, input_schema, output_schema, summary};
    }
};

struct OwnedServiceDescriptor {
    ServiceId id{kInvalidServiceId};
    std::string name;
    std::string summary;
    bool implemented{true};
    std::vector<OwnedMethodDescriptor> methods;

    static OwnedServiceDescriptor FromStatic(const ServiceDescriptor &desc);
};

struct PeerIdentity {
    std::uint32_t pid{0};
    std::uint32_t uid{0};
    std::uint32_t gid{0};
    std::string app_id;
    std::vector<std::string> capabilities;
    bool privileged{false};

    bool HasExplicitCapability(std::string_view cap) const noexcept
    {
        for (const auto &owned : capabilities) {
            if (owned == cap) {
                return true;
            }
        }
        return false;
    }
};

struct CallerContext {
    std::uint64_t client_id{0};
    std::uint64_t caller_req_id{0};
    std::uint32_t pid{0};
    std::uint32_t uid{0};
    std::uint32_t gid{0};
    std::string app_id;
    std::vector<std::string> capabilities;
    bool privileged{false};

    bool HasCapability(std::string_view capability) const noexcept;
};

std::string_view StatusName(Status status) noexcept;
std::string_view RiskLevelName(RiskLevel risk) noexcept;
std::string_view CallModeName(CallMode mode) noexcept;
std::optional<RiskLevel> ParseRiskLevel(std::string_view text) noexcept;
std::optional<CallMode> ParseCallMode(std::string_view text) noexcept;

void EncodeFrameHeader(const FrameHeader &header, std::span<std::uint8_t, 32> out) noexcept;
bool DecodeFrameHeader(std::span<const std::uint8_t, 32> in, FrameHeader &out) noexcept;

std::vector<std::uint8_t> EncodeProxyEnvelope(const CallerContext &caller,
                                              std::span<const std::uint8_t> raw_payload);
bool DecodeProxyEnvelope(std::span<const std::uint8_t> framed, CallerContext &out_caller,
                         std::span<const std::uint8_t> &out_payload);

} // namespace prism::svc
