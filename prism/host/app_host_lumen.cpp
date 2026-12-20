#include "app_host_lumen_p.hpp"

#include "prism/lumen/compiler.hpp"
#include "prism/sdk/client_application.hpp"
#include "prism/sdk/module_session.hpp"

#include <charconv>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <variant>
#include <vector>

namespace prism::sdk {

namespace {

constexpr std::size_t kMaxHotReloadSourceBytes = 256U * 1024U;

struct ParsedActionCall {
    std::uint32_t call_id{0};
    bool has_row{false};
    std::uint32_t list_slot{0};
    std::int64_t row_key{0};
};

static bool ParseUnsigned(std::string_view text, std::uint32_t &out) noexcept
{
    if (text.empty()) {
        return false;
    }

    std::uint32_t parsed = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), parsed);
    if (ec != std::errc{} || ptr != text.data() + text.size()) {
        return false;
    }

    out = parsed;
    return true;
}

static bool ParseSigned(std::string_view text, std::int64_t &out) noexcept
{
    if (text.empty()) {
        return false;
    }

    std::int64_t parsed = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), parsed);
    if (ec != std::errc{} || ptr != text.data() + text.size()) {
        return false;
    }

    out = parsed;
    return true;
}

static bool ParsePrefixedId(std::string_view text, std::string_view prefix,
                            std::uint32_t &out_id) noexcept
{
    if (!text.starts_with(prefix)) {
        return false;
    }

    return ParseUnsigned(text.substr(prefix.size()), out_id);
}

static bool ParseActionCallTarget(std::string_view text, ParsedActionCall &out) noexcept
{
    constexpr std::string_view kPrefix = PRISM_LUMEN_ACTION_CALL_PREFIX;
    if (!text.starts_with(kPrefix)) {
        return false;
    }

    const std::string_view rest = text.substr(kPrefix.size());
    const std::size_t at = rest.find('@');
    if (at == std::string_view::npos) {
        out.has_row = false;
        return ParseUnsigned(rest, out.call_id);
    }

    if (!ParseUnsigned(rest.substr(0, at), out.call_id)) {
        return false;
    }

    const std::string_view row_part = rest.substr(at + 1);
    const std::size_t colon = row_part.find(':');
    if (colon == std::string_view::npos) {
        return false;
    }

    out.has_row = true;
    return ParseUnsigned(row_part.substr(0, colon), out.list_slot) &&
           ParseSigned(row_part.substr(colon + 1), out.row_key);
}

class ControlValueConverter {
public:
    lumen::RuntimeValue operator()(bool v) const noexcept
    {
        return v;
    }

    lumen::RuntimeValue operator()(double v) const noexcept
    {
        return v;
    }

    lumen::RuntimeValue operator()(const std::string &v) const
    {
        return v;
    }
};

static std::vector<std::uint8_t> ReadBinaryFile(const std::filesystem::path &path)
{
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        return {};
    }

    const std::streamoff size = in.tellg();
    if (size <= 0) {
        return {};
    }

    in.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    in.read(reinterpret_cast<char *>(bytes.data()), size);
    if (!in) {
        return {};
    }

    return bytes;
}

static lumen::RuntimeValue ToLumenValue(const runtime::ControlValue &value)
{
    return std::visit(ControlValueConverter{}, value);
}

} // namespace

bool AppHostLumenController::LoadPackage(const launch::AppPackage &package, std::string *diagnostic)
{
    if (!package.manifest.lumen_ui) {
        if (diagnostic) {
            *diagnostic = "Package does not declare a Lumen UI";
        }
        return false;
    }

    const auto &ui = *package.manifest.lumen_ui;
    try {
        std::shared_ptr<const ir::CompiledPackageIR> ir;
        if (ui.ir_cache) {
            const std::filesystem::path pir_path = package.root / *ui.ir_cache;
            if (std::filesystem::is_regular_file(pir_path)) {
                const auto bytes = ReadBinaryFile(pir_path);
                if (!bytes.empty()) {
                    auto loaded = ir::DecodePackageIR(bytes);
                    ir = std::make_shared<const ir::CompiledPackageIR>(std::move(loaded));
                }
            }
        }

        if (!ir) {
            auto compiled = lumen::CompileFile(package.root / ui.entry);
            ir = std::make_shared<const ir::CompiledPackageIR>(std::move(compiled.ir));
        }

        const auto bind = session_.InstallIR(std::move(ir));
        if (!bind.ok) {
            if (diagnostic) {
                *diagnostic = bind.diagnostic;
            }
            return false;
        }

        dirty_ = false;
        force_full_rebuild_ = false;
        pending_delta_ = {};
        return true;
    } catch (const std::exception &error) {
        if (diagnostic) {
            *diagnostic = error.what();
        }
        return false;
    }
}

void AppHostLumenController::AttachSession(ModuleSession &business,
                                           const launch::AppPackage &package)
{
    business.AttachLumenSession(&session_, BatchObserver{this});
    business.ConnectServiceBus(package.manifest.capabilities);
}

runtime::Blueprint AppHostLumenController::BuildBlueprint() const
{
    return session_.BuildBlueprint();
}

void AppHostLumenController::AccumulateDelta(const lumen::BatchDelta &delta)
{
    if (delta.dirty_slots.empty() && !delta.structure_changed) {
        return;
    }

    dirty_ = true;
    pending_delta_.impact = pending_delta_.impact | delta.impact;
    pending_delta_.structure_changed = pending_delta_.structure_changed || delta.structure_changed;
    for (const std::uint32_t slot : delta.dirty_slots) {
        if (std::find(pending_delta_.dirty_slots.begin(), pending_delta_.dirty_slots.end(), slot) ==
            pending_delta_.dirty_slots.end()) {
            pending_delta_.dirty_slots.push_back(slot);
        }
    }
    for (const std::uint32_t chunk : delta.dirty_chunks) {
        if (std::find(pending_delta_.dirty_chunks.begin(), pending_delta_.dirty_chunks.end(),
                      chunk) == pending_delta_.dirty_chunks.end()) {
            pending_delta_.dirty_chunks.push_back(chunk);
        }
    }
}

bool AppHostLumenController::FlushPendingBlueprint(ClientApplication &frontend,
                                                   std::string *diagnostic)
{
    if (!dirty_) {
        return true;
    }

    const lumen::BatchDelta delta = std::move(pending_delta_);
    const bool must_rebuild = force_full_rebuild_ || delta.structure_changed;
    pending_delta_ = {};
    dirty_ = false;
    force_full_rebuild_ = false;

    if (!must_rebuild) {
        if (const auto patches = session_.EvaluateScenePatches(delta);
            patches && frontend.ApplyNodePatches(*patches)) {
            if (diagnostic) {
                diagnostic->clear();
            }
            return true;
        }
    }

    const auto load = frontend.BeginUiLoad();
    return frontend.ReplaceBlueprint(load, session_.BuildBlueprint(), diagnostic);
}

bool AppHostLumenController::HandleAction(std::string_view action, ModuleSession *business)
{
    std::uint32_t id = 0;
    if (ParsePrefixedId(action, PRISM_LUMEN_LOCAL_MUTATION_PREFIX, id)) {
        AccumulateDelta(session_.ApplyLocalMutation(id));
        return true;
    }

    ParsedActionCall parsed{};
    if (ParseActionCallTarget(action, parsed)) {
        const lumen::StructRow *row =
            parsed.has_row ? session_.FindListRow(parsed.list_slot, parsed.row_key) : nullptr;
        const auto event = session_.ResolveActionCall(parsed.call_id, row, std::nullopt);
        if (event && business) {
            business->DeliverTypedAction(*event);
        }
        return true;
    }

    return false;
}

bool AppHostLumenController::HandleHoverAction(std::string_view action, ModuleSession *business)
{
    if (!action.empty()) {
        return HandleAction(action, business);
    }

    const auto event = session_.ResolveNamedAction("clear_hover", {});
    if (event && business) {
        business->DeliverTypedAction(*event);
        return true;
    }

    return false;
}

bool AppHostLumenController::HandleTextEdit(std::string_view action, std::string_view text,
                                            ModuleSession *business)
{
    ParsedActionCall parsed{};
    if (!ParseActionCallTarget(action, parsed)) {
        return false;
    }

    const lumen::StructRow *row =
        parsed.has_row ? session_.FindListRow(parsed.list_slot, parsed.row_key) : nullptr;
    const auto event = session_.ResolveActionCall(parsed.call_id, row, text);
    if (event && business) {
        business->DeliverTypedAction(*event);
    }

    return true;
}

bool AppHostLumenController::HandleControlValue(const runtime::ControlEdit &edit,
                                                ModuleSession *business)
{
    ParsedActionCall parsed{};
    if (!ParseActionCallTarget(edit.action, parsed)) {
        return false;
    }

    const lumen::StructRow *row =
        parsed.has_row ? session_.FindListRow(parsed.list_slot, parsed.row_key) : nullptr;
    const auto value = ToLumenValue(edit.event.value);
    const auto event = session_.ResolveControlActionCall(parsed.call_id, value, row);
    if (event && business) {
        business->DeliverTypedAction(*event);
    }

    return true;
}

std::string AppHostLumenController::ResolvePopupTarget(std::string_view popup_for) const
{
    if (const auto resolved = session_.ResolvePopupActionId(popup_for)) {
        return *resolved;
    }
    return std::string(popup_for);
}

bool AppHostLumenController::HotReloadSource(std::string_view source, std::string_view uri,
                                             std::string *diagnostic)
{
    if (source.empty()) {
        if (diagnostic) {
            *diagnostic = "Hot-reload source must not be empty";
        }
        return false;
    }

    if (source.size() > kMaxHotReloadSourceBytes) {
        if (diagnostic) {
            *diagnostic = "Hot-reload source exceeds 256 KiB safety limit";
        }
        return false;
    }

    const std::string_view effective_uri = uri.empty() ? std::string_view("<hot-reload>") : uri;
    try {
        const auto result = session_.HotReloadSource(source, effective_uri);
        if (!result.ok) {
            if (diagnostic) {
                *diagnostic = result.diagnostic;
            }
            return false;
        }

        dirty_ = true;
        force_full_rebuild_ = true;
        return true;
    } catch (const std::exception &error) {
        if (diagnostic) {
            *diagnostic = error.what();
        }
        return false;
    }
}

bool AppHostLumenController::HotReloadFile(const std::filesystem::path &path,
                                           std::string *diagnostic)
{
    if (path.empty()) {
        if (diagnostic) {
            *diagnostic = "Hot-reload file_path must not be empty";
        }
        return false;
    }

    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec) {
        if (diagnostic) {
            *diagnostic = "Hot-reload file_path is not a regular file: " + path.string();
        }
        return false;
    }

    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size == 0 || size > kMaxHotReloadSourceBytes) {
        if (diagnostic) {
            *diagnostic = "Hot-reload file size is empty or exceeds 256 KiB safety limit";
        }
        return false;
    }

    try {
        const auto result = session_.HotReloadFile(path);
        if (!result.ok) {
            if (diagnostic) {
                *diagnostic = result.diagnostic;
            }
            return false;
        }

        dirty_ = true;
        force_full_rebuild_ = true;
        return true;
    } catch (const std::exception &error) {
        if (diagnostic) {
            *diagnostic = error.what();
        }
        return false;
    }
}

} // namespace prism::sdk
