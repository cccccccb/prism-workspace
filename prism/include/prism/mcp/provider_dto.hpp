#pragma once

#include "prism/mcp/provider_abi.h"

#include <cstdint>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prism::mcp {

inline constexpr std::string_view kProviderOpInvoke = "mcp_invoke";
inline constexpr std::string_view kProviderOpOverview = "mcp_overview";
inline constexpr std::string_view kAttachmentTypeImage = "image";

inline constexpr std::string_view kConfigKeySvcSocket = "svc_socket";
inline constexpr std::string_view kConfigKeyWmSocket = "wm_socket";
inline constexpr std::string_view kConfigKeyLaunchSocket = "launch_socket";
inline constexpr std::string_view kConfigKeyInspectDir = "inspect_dir";
inline constexpr std::string_view kConfigKeyCaptureSocket = "capture_socket";
inline constexpr std::string_view kConfigKeyAppId = "app_id";
inline constexpr std::string_view kConfigKeyAllowSystemWrite = "allow_system_write";

using TemplateVars = std::map<std::string, std::string>;

struct ProviderAttachmentDto {
    std::string type;
    std::string mime_type;
    std::string data_base64;
};

struct ProviderInvokeRequestDto {
    std::string op;
    std::string tool;
    nlohmann::json arguments = nlohmann::json::object();
};

struct ProviderInvokeReplyDto {
    bool ok{false};
    std::string summary;
    nlohmann::json result = nlohmann::json::object();
    bool verified{false};
    TemplateVars template_vars;
    std::vector<std::string> next_suggested_tools;
    std::vector<ProviderAttachmentDto> attachments;
    std::string error_code;
    std::string error_detail;
    std::string error_hint;
    bool recoverable{true};
};

struct ProviderOverviewReplyDto {
    bool ok{false};
    nlohmann::json fragment = nlohmann::json::object();
    TemplateVars summary_vars;
    std::string summary_part;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ProviderAttachmentDto, type, mime_type, data_base64)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ProviderInvokeRequestDto, op, tool, arguments)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ProviderInvokeReplyDto, ok, summary, result,
                                                verified, template_vars, next_suggested_tools,
                                                attachments, error_code, error_detail, error_hint,
                                                recoverable)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ProviderOverviewReplyDto, ok, fragment,
                                                summary_vars, summary_part)

bool WriteJsonToBuffer(const nlohmann::json &payload, PrismMcpStringBuffer *out) noexcept;
void FreeStringBuffer(PrismMcpStringBuffer *buffer) noexcept;

ProviderInvokeReplyDto MakeProviderOk(nlohmann::json result, bool verified = true,
                                      TemplateVars vars = {});
ProviderInvokeReplyDto MakeProviderError(std::string code, std::string detail,
                                         TemplateVars vars = {});

std::optional<std::string> GetJsonString(const nlohmann::json &obj, std::string_view key);
std::optional<std::uint64_t> GetJsonU64(const nlohmann::json &obj, std::string_view key);
std::optional<std::uint32_t> GetJsonU32(const nlohmann::json &obj, std::string_view key);
bool GetJsonBool(const nlohmann::json &obj, std::string_view key, bool fallback = false);

} // namespace prism::mcp
