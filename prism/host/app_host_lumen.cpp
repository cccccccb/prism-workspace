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

runtime::Blueprint AppHostLumenController::BuildBlueprint(double width, double height) const
{
    return session_.BuildBlueprint(width, height);
}

bool AppHostLumenController::FlushPendingBlueprint(ClientApplication &frontend, double width,
                                                   double height, std::string *diagnostic)
{
    if (!dirty_) {
        return true;
    }

    dirty_ = false;
    const auto load = frontend.BeginUiLoad();
    return frontend.ReplaceBlueprint(load, session_.BuildBlueprint(width, height), diagnostic);
}

bool AppHostLumenController::HandleAction(std::string_view action, ModuleSession *business,
                                          double width, double height)
{
    std::uint32_t id = 0;
    if (ParsePrefixedId(action, PRISM_LUMEN_LOCAL_MUTATION_PREFIX, id)) {
        const auto delta = session_.ApplyLocalMutation(id, width, height);
        if (!delta.dirty_slots.empty() || delta.structure_changed) {
            dirty_ = true;
        }
        return true;
    }

    if (ParsePrefixedId(action, PRISM_LUMEN_ACTION_CALL_PREFIX, id)) {
        const auto event = session_.ResolveActionCall(id, nullptr, std::nullopt, width, height);
        if (event && business) {
            business->DeliverTypedAction(*event);
        }
        return true;
    }

    return false;
}

bool AppHostLumenController::HandleTextEdit(std::string_view action, std::string_view text,
                                            ModuleSession *business, double width, double height)
{
    std::uint32_t id = 0;
    if (!ParsePrefixedId(action, PRISM_LUMEN_ACTION_CALL_PREFIX, id)) {
        return false;
    }

    const auto event = session_.ResolveActionCall(id, nullptr, text, width, height);
    if (event && business) {
        business->DeliverTypedAction(*event);
    }

    return true;
}

bool AppHostLumenController::HandleControlValue(const runtime::ControlEdit &edit,
                                                ModuleSession *business, double width,
                                                double height)
{
    std::uint32_t id = 0;
    if (!ParsePrefixedId(edit.action, PRISM_LUMEN_ACTION_CALL_PREFIX, id)) {
        return false;
    }

    const auto value = ToLumenValue(edit.event.value);
    const auto event = session_.ResolveControlActionCall(id, value, nullptr, width, height);
    if (event && business) {
        business->DeliverTypedAction(*event);
    }

    return true;
}

} // namespace prism::sdk
