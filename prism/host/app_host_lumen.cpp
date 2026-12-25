#include "app_host_lumen_p.hpp"

#include "prism/lumen/compiler.hpp"
#include "prism/sdk/client_application.hpp"
#include "prism/sdk/module_session.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <variant>
#include <vector>

namespace prism::sdk {

namespace {

constexpr std::size_t kMaxHotReloadSourceBytes = 256U * 1024U;

std::vector<lumen::LoopEvalFrame> ResolveBindingFrames(const lumen::LumenSession &session,
                                                       const runtime::EventBinding &binding)
{
    if (!binding.has_row) {
        return {};
    }
    std::vector<lumen::LoopRowLocator> parents;
    parents.reserve(binding.parent_rows.size());
    for (const auto &ref : binding.parent_rows) {
        parents.push_back({ref.list_index, ref.row_key});
    }
    return session.ResolveEventLoopFrames(binding.list_index, binding.list_slot, binding.row_key,
                                          parents);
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
    if (!dirty_ || frontend.HasPendingInstall()) {
        // Defer flushing while an async image/scene install is still in flight so
        // non-structural deltas remain incremental patches instead of forcing a rebuild.
        return true;
    }

    const bool must_rebuild = force_full_rebuild_ || pending_delta_.structure_changed;
    const lumen::BatchDelta delta = std::move(pending_delta_);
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

bool AppHostLumenController::HandleEvent(const runtime::EventBinding &binding,
                                         ModuleSession *business)
{
    if (binding.kind == runtime::EventTargetKind::LumenLocalMut) {
        AccumulateDelta(session_.ApplyLocalMutation(binding.target_id));
        return true;
    }

    if (binding.kind == runtime::EventTargetKind::LumenActionCall) {
        const auto frames = ResolveBindingFrames(session_, binding);
        const auto event =
            session_.ResolveActionCallWithFrames(binding.target_id, frames, std::nullopt);
        if (event && business) {
            business->DeliverTypedAction(*event);
        }
        return true;
    }

    return false;
}

bool AppHostLumenController::HandleTextEdit(const runtime::TextEdit &edit, ModuleSession *business)
{
    if (edit.event.kind != runtime::EventTargetKind::LumenActionCall) {
        return false;
    }

    const auto frames = ResolveBindingFrames(session_, edit.event);
    const auto event =
        session_.ResolveActionCallWithFrames(edit.event.target_id, frames, edit.text);
    if (event && business) {
        business->DeliverTypedAction(*event);
    }

    return true;
}

bool AppHostLumenController::HandleControlValue(const runtime::ControlEdit &edit,
                                                ModuleSession *business)
{
    if (edit.binding.kind == runtime::EventTargetKind::None) {
        return true;
    }
    if (edit.binding.kind != runtime::EventTargetKind::LumenActionCall) {
        return false;
    }

    const auto frames = ResolveBindingFrames(session_, edit.binding);
    const auto value = ToLumenValue(edit.event.value);
    const auto event =
        session_.ResolveControlActionCallWithFrames(edit.binding.target_id, value, frames);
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
