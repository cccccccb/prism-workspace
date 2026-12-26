#pragma once

#include "prism/contracts/events.hpp"
#include "prism/contracts/theme.hpp"
#include "prism/launch/package.hpp"
#include "prism/lumen/runtime.hpp"
#include "prism/runtime/scene.hpp"
#include "prism/sdk/module_session.hpp"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prism::sdk {

class ClientApplication;

// Generic owner-thread host for compositor-mounted Lumen decoration surfaces
// (prism_window_decoration_v1). Loads the package's optional decoration_entry
// Lumen IR once and instantiates one LumenSession + Scene per attached node_id,
// sharing ClientApplication's TextShaper (prism.fonts), ThemeSnapshot, and
// Skia RasterRenderer. Contains zero application-specific business logic.
class AppHostDecorationController {
public:
    AppHostDecorationController() = default;

    bool LoadPackage(const launch::AppPackage &package, std::string *diagnostic = nullptr);
    void AttachFrontend(ClientApplication &frontend, ModuleSession *business);
    void DetachFrontend(ClientApplication &frontend) noexcept;

    bool Attach(std::uint64_t node_id);
    bool Detach(std::uint64_t node_id);
    bool SetSlot(std::uint64_t node_id, std::string_view slot_name, DecorationSlotValue value);
    bool StartMove(std::uint64_t node_id, std::uint32_t serial);

    void ApplyTheme(const contracts::ThemeSnapshot &theme);
    void Pump(std::uint64_t now_ns);
    int TimeoutMs(std::uint64_t now_ns, int maximum_ms) const noexcept;

    bool HasDecorationUi() const noexcept
    {
        return ir_ != nullptr;
    }

private:
    struct SurfaceEntry {
        lumen::LumenSession session;
        std::unique_ptr<runtime::Scene> scene;
        lumen::BatchDelta pending_delta{};
        int width{0};
        int header_height{0};
        int corner_skirt{0};
        contracts::LogicalPoint last_pointer{};
        std::uint32_t last_press_serial{0};
        std::uint64_t last_anim_submit_ns{0};
        bool attached_to_frontend{false};
        bool configured{false};
        bool dirty{false};
        bool needs_submit{false};
    };

    void OnConfigure(std::uint64_t node_id, int width, int header_height, int corner_skirt);
    void OnClosed(std::uint64_t node_id);
    void OnInput(std::uint64_t node_id, const contracts::WindowEvent &event);

    void AccumulateDelta(SurfaceEntry &surface, const lumen::BatchDelta &delta);
    bool RebuildScene(SurfaceEntry &surface);
    void FlushSurface(std::uint64_t node_id, SurfaceEntry &surface, std::uint64_t now_ns);
    void DispatchBinding(std::uint64_t node_id, SurfaceEntry &surface,
                         const runtime::EventBinding &binding,
                         std::optional<contracts::NodeId> target_node);

    std::shared_ptr<const ir::CompiledPackageIR> ir_;
    std::vector<lumen::ContractSlotSpec> slot_schema_;
    std::vector<lumen::ContractActionSpec> action_schema_;
    std::map<std::string, std::uint32_t, std::less<>> slot_by_name_;
    std::map<std::uint64_t, SurfaceEntry> surfaces_;
    std::optional<contracts::ThemeSnapshot> theme_;
    ClientApplication *frontend_{nullptr};
    ModuleSession *business_{nullptr};
};

} // namespace prism::sdk
