#include "prism/lumen/compiler.hpp"
#include "prism/lumen/host_inspect.hpp"
#include "prism/mcp/provider_abi.h"
#include "prism/mcp/provider_dto.hpp"

#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kProviderId = "lumen";
constexpr std::string_view kToolLumenValidate = "prism_lumen_validate";
constexpr std::string_view kDefaultUri = "<mcp>";
constexpr std::string_view kErrInvalidArgument = "invalid_argument";
constexpr std::string_view kErrCompileError = "compile_error";
constexpr std::string_view kErrUnknownTool = "unknown_tool";

struct LumenValidateResultDto {
    nlohmann::json report = nlohmann::json::object();
    std::vector<prism::lumen::HostSlotSnapshotDto> slots;
    std::vector<prism::lumen::HostActionMetaDto> actions;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(LumenValidateResultDto, report, slots, actions)

class LumenMcpProvider {
public:
    prism::mcp::ProviderInvokeReplyDto Invoke(std::string_view tool_name,
                                              const nlohmann::json &args) const
    {
        if (tool_name != kToolLumenValidate) {
            return prism::mcp::MakeProviderError(std::string(kErrUnknownTool),
                                                 std::string(tool_name));
        }

        const auto source = prism::mcp::GetJsonString(args, "source");
        const auto file_path = prism::mcp::GetJsonString(args, "file_path");
        if (!source && !file_path) {
            return prism::mcp::MakeProviderError(std::string(kErrInvalidArgument),
                                                 "Provide either 'source' or 'file_path'");
        }

        try {
            const prism::lumen::CompileResult compiled =
                source
                    ? prism::lumen::CompileMemory(
                          *source,
                          prism::mcp::GetJsonString(args, "uri").value_or(std::string(kDefaultUri)))
                    : prism::lumen::CompileFile(*file_path);
            const LumenValidateResultDto dto{
                nlohmann::json::parse(
                    prism::lumen::FormatIRReportJson(compiled.ir, compiled.summary)),
                prism::lumen::ExtractIrSlotSpecs(compiled.ir),
                prism::lumen::ExtractIrActions(compiled.ir),
            };
            return prism::mcp::MakeProviderOk(nlohmann::json(dto), true);
        } catch (const prism::compiler::CompilerError &error) {
            return prism::mcp::MakeProviderError(
                std::string(kErrCompileError), error.what(),
                {{"line", std::to_string(error.Line())},
                 {"column", std::to_string(error.Span().begin.column)}});
        } catch (const std::exception &error) {
            return prism::mcp::MakeProviderError(std::string(kErrCompileError), error.what(),
                                                 {{"line", "0"}, {"column", "0"}});
        }
    }
};

PrismMcpProviderHandle *CreateProvider(const char *)
{
    return reinterpret_cast<PrismMcpProviderHandle *>(new LumenMcpProvider());
}

void DestroyProvider(PrismMcpProviderHandle *handle)
{
    delete reinterpret_cast<LumenMcpProvider *>(handle);
}

int InvokeProvider(PrismMcpProviderHandle *handle, const char *tool_name,
                   const char *arguments_json, PrismMcpStringBuffer *out_reply_json)
{
    if (!handle || !tool_name || !out_reply_json) {
        return 0;
    }

    const auto *provider = reinterpret_cast<const LumenMcpProvider *>(handle);
    const nlohmann::json parsed = (arguments_json && arguments_json[0] != '\0')
                                      ? nlohmann::json::parse(arguments_json, nullptr, false)
                                      : nlohmann::json::object();
    const nlohmann::json &args = parsed.is_object() ? parsed : nlohmann::json::object();
    const auto reply = provider->Invoke(tool_name, args);
    return prism::mcp::WriteJsonToBuffer(nlohmann::json(reply), out_reply_json) ? 1 : 0;
}

const PrismMcpProviderVTable kVTable = {
    PRISM_MCP_PROVIDER_ABI_VERSION,
    kProviderId.data(),
    CreateProvider,
    DestroyProvider,
    InvokeProvider,
    nullptr,
    nullptr,
    prism::mcp::FreeStringBuffer,
};

} // namespace

extern "C" __attribute__((visibility("default"))) const PrismMcpProviderVTable *
prism_mcp_provider_entry(void)
{
    return &kVTable;
}
