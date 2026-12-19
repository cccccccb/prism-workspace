#include "prism/mcp/provider_dto.hpp"

#include <cstdlib>
#include <cstring>
#include <limits>
#include <utility>

namespace prism::mcp {

bool WriteJsonToBuffer(const nlohmann::json &payload, PrismMcpStringBuffer *out) noexcept
{
    if (!out) {
        return false;
    }

    out->data = nullptr;
    out->size = 0;

    try {
        const std::string dumped = payload.dump();
        char *buf = static_cast<char *>(std::malloc(dumped.size() + 1U));
        if (!buf) {
            return false;
        }
        std::memcpy(buf, dumped.data(), dumped.size());
        buf[dumped.size()] = '\0';
        out->data = buf;
        out->size = dumped.size();
        return true;
    } catch (...) {
        return false;
    }
}

void FreeStringBuffer(PrismMcpStringBuffer *buffer) noexcept
{
    if (!buffer) {
        return;
    }

    std::free(buffer->data);
    buffer->data = nullptr;
    buffer->size = 0;
}

ProviderInvokeReplyDto MakeProviderOk(nlohmann::json result, bool verified, TemplateVars vars)
{
    ProviderInvokeReplyDto reply;
    reply.ok = true;
    reply.result = std::move(result);
    reply.verified = verified;
    reply.template_vars = std::move(vars);
    return reply;
}

ProviderInvokeReplyDto MakeProviderError(std::string code, std::string detail, TemplateVars vars)
{
    ProviderInvokeReplyDto reply;
    reply.ok = false;
    reply.verified = false;
    reply.error_code = std::move(code);
    reply.error_detail = std::move(detail);
    reply.template_vars = std::move(vars);
    return reply;
}

std::optional<std::string> GetJsonString(const nlohmann::json &obj, std::string_view key)
{
    const std::string name(key);
    if (!obj.is_object() || !obj.contains(name) || !obj.at(name).is_string()) {
        return std::nullopt;
    }

    return obj.at(name).get<std::string>();
}

std::optional<std::uint64_t> GetJsonU64(const nlohmann::json &obj, std::string_view key)
{
    const std::string name(key);
    if (!obj.is_object() || !obj.contains(name)) {
        return std::nullopt;
    }

    const auto &value = obj.at(name);
    if (value.is_number_unsigned()) {
        return value.get<std::uint64_t>();
    }
    if (value.is_number_integer()) {
        const auto signed_val = value.get<std::int64_t>();
        if (signed_val >= 0) {
            return static_cast<std::uint64_t>(signed_val);
        }
    }

    return std::nullopt;
}

std::optional<std::uint32_t> GetJsonU32(const nlohmann::json &obj, std::string_view key)
{
    const auto val = GetJsonU64(obj, key);
    if (!val || *val > std::numeric_limits<std::uint32_t>::max()) {
        return std::nullopt;
    }

    return static_cast<std::uint32_t>(*val);
}

bool GetJsonBool(const nlohmann::json &obj, std::string_view key, bool fallback)
{
    const std::string name(key);
    if (!obj.is_object() || !obj.contains(name) || !obj.at(name).is_boolean()) {
        return fallback;
    }

    return obj.at(name).get<bool>();
}

} // namespace prism::mcp
