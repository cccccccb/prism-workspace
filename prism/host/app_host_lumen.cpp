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

static bool ParsePrefixedId(std::string_view text, std::string_view prefix,
                            std::uint32_t &out_id) noexcept
{
    if (!text.starts_with(prefix)) {
        return false;
    }

    const std::string_view rest = text.substr(prefix.size());
    if (rest.empty()) {
        return false;
    }

    std::uint32_t parsed = 0;
    const auto [ptr, ec] = std::from_chars(rest.data(), rest.data() + rest.size(), parsed);
    if (ec != std::errc{} || ptr != rest.data() + rest.size()) {
        return false;
    }

    out_id = parsed;
    return true;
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

bool AppHostLumenController::FlushPendingBlueprint(ClientApplication &frontend,
                                                   std::string *diagnostic)
{
    if (!dirty_) {
        return true;
    }

    dirty_ = false;
    const auto load = frontend.BeginUiLoad();
    return frontend.ReplaceBlueprint(load, session_.BuildBlueprint(), diagnostic);
}

bool AppHostLumenController::HandleAction(std::string_view action, ModuleSession *business)
{
    std::uint32_t id = 0;
    if (ParsePrefixedId(action, PRISM_LUMEN_LOCAL_MUTATION_PREFIX, id)) {
        const auto delta = session_.ApplyLocalMutation(id);
        if (!delta.dirty_slots.empty() || delta.structure_changed) {
            dirty_ = true;
        }
        return true;
    }

    if (ParsePrefixedId(action, PRISM_LUMEN_ACTION_CALL_PREFIX, id)) {
        const auto event = session_.ResolveActionCall(id, nullptr, std::nullopt);
        if (event && business) {
            business->DeliverTypedAction(*event);
        }
        return true;
    }

    return false;
}

bool AppHostLumenController::HandleTextEdit(std::string_view action, std::string_view text,
                                            ModuleSession *business)
{
    std::uint32_t id = 0;
    if (!ParsePrefixedId(action, PRISM_LUMEN_ACTION_CALL_PREFIX, id)) {
        return false;
    }

    const auto event = session_.ResolveActionCall(id, nullptr, text);
    if (event && business) {
        business->DeliverTypedAction(*event);
    }

    return true;
}

bool AppHostLumenController::HandleControlValue(const runtime::ControlEdit &edit,
                                                ModuleSession *business)
{
    std::uint32_t id = 0;
    if (!ParsePrefixedId(edit.action, PRISM_LUMEN_ACTION_CALL_PREFIX, id)) {
        return false;
    }

    const auto value = ToLumenValue(edit.event.value);
    const auto event = session_.ResolveControlActionCall(id, value, nullptr);
    if (event && business) {
        business->DeliverTypedAction(*event);
    }

    return true;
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
        return true;
    } catch (const std::exception &error) {
        if (diagnostic) {
            *diagnostic = error.what();
        }
        return false;
    }
}

} // namespace prism::sdk
