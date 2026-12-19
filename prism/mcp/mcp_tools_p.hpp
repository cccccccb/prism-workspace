#pragma once

#include "mcp_protocol.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace prism::mcp {

std::optional<std::string> GetStringArg(const nlohmann::json &args, std::string_view key);
bool GetBoolArg(const nlohmann::json &args, std::string_view key, bool fallback);
std::optional<std::uint32_t> GetU32Arg(const nlohmann::json &args, std::string_view key);
std::optional<std::uint64_t> GetU64Arg(const nlohmann::json &args, std::string_view key);

class ToolHandlers {
public:
    ToolHandlers(PrismBridge &bridge, const McpCatalog &catalog, const McpErrorBuilder &errors,
                 const McpResponseFormatter &formatter)
        : bridge_(bridge), catalog_(catalog), errors_(errors), formatter_(formatter)
    {
    }

    McpToolResult Dispatch(McpToolType tool, const nlohmann::json &args);

private:
    McpToolResult ReadGuide(const nlohmann::json &args);
    McpToolResult GetOverview(const nlohmann::json &args);
    McpToolResult ListServices(const nlohmann::json &args);
    McpToolResult GetWindowTree(const nlohmann::json &args);
    McpToolResult SystemInfo(const nlohmann::json &args);
    McpToolResult LaunchApp(const nlohmann::json &args);
    McpToolResult ExecuteThemeControl(const WindowControlOpSpec &spec, const std::string &value);
    McpToolResult ExecuteWmDirectControl(const WindowControlOpSpec &spec, const std::string &value);
    McpToolResult WindowControl(const nlohmann::json &args);
    McpToolResult SettingsGet(const nlohmann::json &args);
    McpToolResult SettingsSet(const nlohmann::json &args);
    McpToolResult FsList(const nlohmann::json &args);
    McpToolResult FsRead(const nlohmann::json &args);
    McpToolResult FsWrite(const nlohmann::json &args);
    McpToolResult CallService(const nlohmann::json &args);

    McpToolResult LumenValidate(const nlohmann::json &args);
    McpToolResult LumenHotReload(const nlohmann::json &args);
    McpToolResult InspectAppUi(const nlohmann::json &args);
    McpToolResult InvokeAppAction(const nlohmann::json &args);
    McpToolResult CaptureScreenshot(const nlohmann::json &args);

    PrismBridge &bridge_;
    const McpCatalog &catalog_;
    const McpErrorBuilder &errors_;
    const McpResponseFormatter &formatter_;
};

} // namespace prism::mcp
