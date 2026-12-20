#pragma once

#include "prism/launch/package.hpp"
#include "prism/lumen/runtime.hpp"
#include "prism/runtime/blueprint.hpp"
#include "prism/runtime/control_value.hpp"

#include <memory>
#include <string>
#include <string_view>

namespace prism::sdk {

class ClientApplication;
class ModuleSession;

class AppHostLumenController {
public:
    AppHostLumenController() = default;

    bool LoadPackage(const launch::AppPackage &package, std::string *diagnostic = nullptr);
    void AttachSession(ModuleSession &business, const launch::AppPackage &package);

    runtime::Blueprint BuildBlueprint() const;
    bool FlushPendingBlueprint(ClientApplication &frontend, std::string *diagnostic = nullptr);

    bool HandleAction(std::string_view action, ModuleSession *business);
    bool HandleHoverAction(std::string_view action, ModuleSession *business);
    bool HandleTextEdit(std::string_view action, std::string_view text, ModuleSession *business);
    bool HandleControlValue(const runtime::ControlEdit &edit, ModuleSession *business);
    std::string ResolvePopupTarget(std::string_view popup_for) const;
    bool HotReloadSource(std::string_view source, std::string_view uri,
                         std::string *diagnostic = nullptr);
    bool HotReloadFile(const std::filesystem::path &path, std::string *diagnostic = nullptr);

    bool HasPendingUpdate() const noexcept
    {
        return dirty_;
    }

    const lumen::LumenSession &Session() const noexcept
    {
        return session_;
    }

private:
    void AccumulateDelta(const lumen::BatchDelta &delta);

    struct BatchObserver {
        AppHostLumenController *controller{nullptr};

        void operator()(const lumen::BatchDelta &delta) const
        {
            if (controller) {
                controller->AccumulateDelta(delta);
            }
        }
    };

    lumen::LumenSession session_;
    lumen::BatchDelta pending_delta_{};
    bool dirty_{false};
    bool force_full_rebuild_{false};
};

} // namespace prism::sdk
