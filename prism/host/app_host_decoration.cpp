#include "app_host_decoration_p.hpp"

#include "prism/host/event_wait.hpp"
#include "prism/lumen/compiler.hpp"
#include "prism/sdk/client_application.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <utility>
#include <variant>

namespace prism::sdk {

namespace {

constexpr std::uint64_t kDecorationFrameIntervalNs = 16'666'667ULL;

std::vector<std::uint8_t> ReadDecorationBinary(const std::filesystem::path &path)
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

class SlotValueToLumen {
public:
    lumen::RuntimeValue operator()(std::monostate) const noexcept
    {
        return {};
    }

    lumen::RuntimeValue operator()(double v) const noexcept
    {
        return v;
    }

    lumen::RuntimeValue operator()(bool v) const noexcept
    {
        return v;
    }

    lumen::RuntimeValue operator()(const std::string &v) const
    {
        return v;
    }

    lumen::RuntimeValue operator()(std::uint32_t rgba) const noexcept
    {
        return rgba;
    }
};

} // namespace

bool AppHostDecorationController::LoadPackage(const launch::AppPackage &package,
                                              std::string *diagnostic)
{
    ir_.reset();
    slot_schema_.clear();
    action_schema_.clear();
    slot_by_name_.clear();

    if (!package.manifest.lumen_ui || !package.manifest.lumen_ui->decoration_entry) {
        return true;
    }

    const auto &ui = *package.manifest.lumen_ui;
    try {
        std::shared_ptr<const ir::CompiledPackageIR> loaded_ir;
        if (ui.decoration_ir_cache) {
            const std::filesystem::path pir_path = package.root / *ui.decoration_ir_cache;
            if (std::filesystem::is_regular_file(pir_path)) {
                const auto bytes = ReadDecorationBinary(pir_path);
                if (!bytes.empty()) {
                    auto decoded = ir::DecodePackageIR(bytes);
                    loaded_ir = std::make_shared<const ir::CompiledPackageIR>(std::move(decoded));
                }
            }
        }

        if (!loaded_ir) {
            auto compiled = lumen::CompileFile(package.root / *ui.decoration_entry);
            loaded_ir = std::make_shared<const ir::CompiledPackageIR>(std::move(compiled.ir));
        }

        for (const auto &slot : loaded_ir->slots) {
            if (slot.is_local) {
                continue;
            }
            std::string struct_name;
            if (slot.struct_layout != ir::kInvalidIndex &&
                slot.struct_layout < loaded_ir->struct_layouts.size()) {
                struct_name = std::string(
                    loaded_ir->String(loaded_ir->struct_layouts[slot.struct_layout].name));
            }
            const auto local_index = static_cast<std::uint32_t>(slot_schema_.size());
            std::string name(loaded_ir->String(slot.name));
            slot_by_name_.emplace(name, local_index);
            slot_schema_.push_back({std::move(name), slot.type, std::move(struct_name)});
        }

        for (const auto &action : loaded_ir->actions) {
            action_schema_.push_back(
                {std::string(loaded_ir->String(action.name)), action.params.count});
        }

        ir_ = std::move(loaded_ir);
        return true;
    } catch (const std::exception &error) {
        if (diagnostic) {
            *diagnostic = error.what();
        }
        return false;
    }
}

void AppHostDecorationController::AttachFrontend(ClientApplication &frontend,
                                                 ModuleSession *business)
{
    frontend_ = &frontend;
    business_ = business;
    theme_ = frontend.CurrentTheme();

    frontend.OnDecorationConfigure(
        std::bind_front(&AppHostDecorationController::OnConfigure, this));
    frontend.OnDecorationClosed(std::bind_front(&AppHostDecorationController::OnClosed, this));
    frontend.OnDecorationInput(std::bind_front(&AppHostDecorationController::OnInput, this));

    for (auto &[node_id, surface] : surfaces_) {
        if (!surface.attached_to_frontend) {
            surface.attached_to_frontend = frontend.AttachDecoration(node_id);
        }
    }
}

void AppHostDecorationController::DetachFrontend(ClientApplication &frontend) noexcept
{
    frontend.OnDecorationConfigure({});
    frontend.OnDecorationClosed({});
    frontend.OnDecorationInput({});
    surfaces_.clear();
    frontend_ = nullptr;
    business_ = nullptr;
}

bool AppHostDecorationController::Attach(std::uint64_t node_id)
{
    if (!ir_ || !node_id) {
        return false;
    }
    if (surfaces_.contains(node_id)) {
        return true;
    }

    SurfaceEntry entry;
    entry.session.RegisterModuleSchema(slot_schema_, action_schema_);
    const auto bind = entry.session.InstallIR(ir_);
    if (!bind.ok) {
        return false;
    }
    if (frontend_) {
        entry.attached_to_frontend = frontend_->AttachDecoration(node_id);
    }
    surfaces_.emplace(node_id, std::move(entry));
    return true;
}

bool AppHostDecorationController::Detach(std::uint64_t node_id)
{
    auto it = surfaces_.find(node_id);
    if (it == surfaces_.end()) {
        return false;
    }
    if (frontend_ && it->second.attached_to_frontend) {
        (void)frontend_->DetachDecoration(node_id);
    }
    surfaces_.erase(it);
    return true;
}

bool AppHostDecorationController::SetSlot(std::uint64_t node_id, std::string_view slot_name,
                                          DecorationSlotValue value)
{
    auto surf_it = surfaces_.find(node_id);
    if (surf_it == surfaces_.end()) {
        return false;
    }
    const auto slot_it = slot_by_name_.find(slot_name);
    if (slot_it == slot_by_name_.end()) {
        return false;
    }

    auto &surface = surf_it->second;
    surface.session.BeginStateBatch();
    const bool ok =
        surface.session.SetModuleScalar(slot_it->second, std::visit(SlotValueToLumen{}, value));
    const auto delta = surface.session.CommitStateBatch();
    if (!ok) {
        return false;
    }
    AccumulateDelta(surface, delta);
    return true;
}

bool AppHostDecorationController::StartMove(std::uint64_t node_id, std::uint32_t serial)
{
    if (!frontend_ || !node_id) {
        return false;
    }
    auto it = surfaces_.find(node_id);
    if (it == surfaces_.end() || !it->second.attached_to_frontend) {
        return false;
    }
    if (it->second.scene) {
        it->second.scene->CancelInput();
    }
    return frontend_->StartDecorationMove(node_id, serial);
}

void AppHostDecorationController::ApplyTheme(const contracts::ThemeSnapshot &theme)
{
    theme_ = theme;
    for (auto &[node_id, surface] : surfaces_) {
        (void)node_id;
        if (surface.scene) {
            std::string diag;
            if (surface.scene->ApplyTheme(theme, &diag)) {
                surface.needs_submit = true;
            }
        }
    }
}

void AppHostDecorationController::AccumulateDelta(SurfaceEntry &surface,
                                                  const lumen::BatchDelta &delta)
{
    if (delta.dirty_slots.empty() && !delta.structure_changed) {
        return;
    }
    surface.dirty = true;
    surface.pending_delta.impact = surface.pending_delta.impact | delta.impact;
    surface.pending_delta.structure_changed =
        surface.pending_delta.structure_changed || delta.structure_changed;
    for (const std::uint32_t slot : delta.dirty_slots) {
        if (std::find(surface.pending_delta.dirty_slots.begin(),
                      surface.pending_delta.dirty_slots.end(),
                      slot) == surface.pending_delta.dirty_slots.end()) {
            surface.pending_delta.dirty_slots.push_back(slot);
        }
    }
}

bool AppHostDecorationController::RebuildScene(SurfaceEntry &surface)
{
    if (!frontend_ || !surface.configured) {
        return false;
    }

    auto blueprint = surface.session.BuildBlueprint();
    auto next = std::make_unique<runtime::Scene>(
        std::move(blueprint), frontend_->SharedTextShaper(), frontend_->DefaultFontId(), theme_);
    const int total_h = surface.header_height + surface.corner_skirt;
    next->SetViewport({static_cast<double>(surface.width), static_cast<double>(total_h)});
    next->EnableAnimations();
    if (surface.scene) {
        next->AdoptTransitionsFrom(*surface.scene);
    }

    surface.scene = std::move(next);
    surface.needs_submit = true;
    return true;
}

void AppHostDecorationController::OnConfigure(std::uint64_t node_id, int width, int header_height,
                                              int corner_skirt)
{
    auto it = surfaces_.find(node_id);
    if (it == surfaces_.end()) {
        return;
    }
    auto &surface = it->second;
    const bool size_changed = !surface.configured || surface.width != width ||
                              surface.header_height != header_height ||
                              surface.corner_skirt != corner_skirt;
    surface.width = std::clamp(width, 1, 4096);
    surface.header_height = std::clamp(header_height, 1, 512);
    surface.corner_skirt = std::clamp(corner_skirt, 0, 256);
    surface.configured = true;

    if (!surface.scene) {
        (void)RebuildScene(surface);
    } else if (size_changed) {
        const int total_h = surface.header_height + surface.corner_skirt;
        surface.scene->SetViewport(
            {static_cast<double>(surface.width), static_cast<double>(total_h)});
        surface.needs_submit = true;
    }
}

void AppHostDecorationController::OnClosed(std::uint64_t node_id)
{
    auto it = surfaces_.find(node_id);
    if (it != surfaces_.end()) {
        surfaces_.erase(it);
    }
    if (business_) {
        business_->DeliverDecorationClosed(node_id);
    }
}

void AppHostDecorationController::DispatchBinding(std::uint64_t node_id, SurfaceEntry &surface,
                                                  const runtime::EventBinding &binding,
                                                  std::optional<contracts::NodeId> target_node)
{
    if (binding.kind == runtime::EventTargetKind::LumenLocalMut) {
        AccumulateDelta(surface, surface.session.ApplyLocalMutation(binding.target_id));
        return;
    }
    if (binding.kind != runtime::EventTargetKind::LumenActionCall || !business_) {
        return;
    }
    const auto resolved = surface.session.ResolveActionCall(binding.target_id);
    if (!resolved || resolved->name.empty()) {
        return;
    }

    contracts::LogicalRect rect{};
    if (surface.scene) {
        if (target_node && *target_node) {
            rect = surface.scene->Bounds(*target_node);
        } else if (const auto hit = surface.scene->HitTest(surface.last_pointer)) {
            rect = surface.scene->Bounds(hit->node);
        }
    }
    business_->DeliverDecorationAction(node_id, resolved->name, surface.last_press_serial, rect.x,
                                       rect.y, rect.width, rect.height);
}

void AppHostDecorationController::OnInput(std::uint64_t node_id,
                                          const contracts::WindowEvent &event)
{
    auto it = surfaces_.find(node_id);
    if (it == surfaces_.end() || !it->second.scene || !it->second.configured) {
        return;
    }
    auto &surface = it->second;

    if (const auto *enter = std::get_if<contracts::PointerEnterEvent>(&event)) {
        surface.last_pointer = enter->position;
    } else if (const auto *motion = std::get_if<contracts::PointerMotionEvent>(&event)) {
        surface.last_pointer = motion->position;
    } else if (const auto *btn = std::get_if<contracts::PointerButtonEvent>(&event)) {
        surface.last_pointer = btn->position;
        if (btn->state == contracts::ButtonState::Pressed &&
            btn->button == contracts::PointerButton::Primary) {
            surface.last_press_serial = btn->protocol_serial;
        }
    }

    const auto result = surface.scene->HandleInput(event, surface.scene->InputGeometry());
    if (result.changed) {
        surface.needs_submit = true;
    }

    const auto gestures = surface.scene->TakeGestureEvents();
    for (const auto &gesture : gestures) {
        if (gesture.phase == contracts::GesturePhase::Begin && business_ &&
            !gesture.action.empty()) {
            business_->DeliverDecorationAction(
                node_id, gesture.action, gesture.serial, gesture.target_bounds.x,
                gesture.target_bounds.y, gesture.target_bounds.width, gesture.target_bounds.height);
        }
    }

    // Re-lookup in case a gesture callback detached this decoration surface.
    it = surfaces_.find(node_id);
    if (it == surfaces_.end()) {
        return;
    }
    if (result.hover_leave) {
        DispatchBinding(node_id, it->second, *result.hover_leave, std::nullopt);
    }
    it = surfaces_.find(node_id);
    if (it == surfaces_.end()) {
        return;
    }
    if (result.hover_enter) {
        DispatchBinding(node_id, it->second, *result.hover_enter, std::nullopt);
    }
    it = surfaces_.find(node_id);
    if (it == surfaces_.end()) {
        return;
    }
    for (const auto &watch_ev : result.watch_events) {
        DispatchBinding(node_id, it->second, watch_ev, std::nullopt);
        it = surfaces_.find(node_id);
        if (it == surfaces_.end()) {
            return;
        }
    }
    if (result.activation) {
        DispatchBinding(node_id, it->second, result.activation->event, result.activation->node);
    }
}

void AppHostDecorationController::FlushSurface(std::uint64_t node_id, SurfaceEntry &surface,
                                               std::uint64_t now_ns)
{
    if (!frontend_ || !surface.configured) {
        return;
    }

    if (!surface.scene) {
        surface.pending_delta = {};
        surface.dirty = false;
        (void)RebuildScene(surface);
    } else if (surface.dirty) {
        const lumen::BatchDelta delta = std::move(surface.pending_delta);
        surface.pending_delta = {};
        surface.dirty = false;

        bool patched = false;
        if (!delta.structure_changed) {
            if (const auto patches = surface.session.EvaluateScenePatches(delta);
                patches && surface.scene->ApplyNodePatches(*patches)) {
                patched = true;
                surface.needs_submit = true;
            }
        }
        if (!patched) {
            (void)RebuildScene(surface);
        }
    }

    if (!surface.scene) {
        return;
    }

    if (surface.scene->HasActiveAnimations()) {
        const bool frame_due = surface.needs_submit || surface.last_anim_submit_ns == 0U ||
                               now_ns >= surface.last_anim_submit_ns + kDecorationFrameIntervalNs;
        if (frame_due && surface.scene->AdvanceAnimations(now_ns)) {
            surface.needs_submit = true;
        }
    } else {
        surface.last_anim_submit_ns = 0U;
    }

    if (!surface.needs_submit && surface.scene->PendingDirty() == runtime::Dirty::None) {
        return;
    }

    auto list = surface.scene->Build(contracts::WindowId{1});
    surface.scene->ApplyInputSnapshot(surface.scene->InputGeometry());
    surface.needs_submit = false;
    if (surface.scene->HasActiveAnimations()) {
        surface.last_anim_submit_ns = now_ns;
    }
    if (!list) {
        return;
    }

    const int total_h = surface.header_height + surface.corner_skirt;
    auto shared_list = std::make_shared<const contracts::DisplayList>(std::move(*list));
    (void)frontend_->SubmitDecorationFrame(node_id, surface.width, total_h, surface.header_height,
                                           std::move(shared_list));
}

void AppHostDecorationController::Pump(std::uint64_t now_ns)
{
    if (!frontend_) {
        return;
    }
    for (auto &[node_id, surface] : surfaces_) {
        FlushSurface(node_id, surface, now_ns);
    }
}

int AppHostDecorationController::TimeoutMs(std::uint64_t now_ns, int maximum_ms) const noexcept
{
    int wait = maximum_ms;
    for (const auto &[node_id, surface] : surfaces_) {
        (void)node_id;
        if (!surface.configured) {
            continue;
        }
        if (surface.dirty || surface.needs_submit) {
            return 0;
        }
        if (surface.scene && surface.scene->HasActiveAnimations()) {
            const std::uint64_t paced =
                surface.last_anim_submit_ns > 0U
                    ? (surface.last_anim_submit_ns + kDecorationFrameIntervalNs)
                    : now_ns;
            const auto deadline = surface.scene->NextAnimationDeadlineNs(now_ns);
            const std::uint64_t target = deadline ? std::max(*deadline, paced) : paced;
            wait = host::Timeout(now_ns, target, wait);
        }
    }
    return wait;
}

} // namespace prism::sdk
