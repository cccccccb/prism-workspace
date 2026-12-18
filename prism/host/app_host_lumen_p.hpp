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

    runtime::Blueprint BuildBlueprint(double width, double height) const;
    bool FlushPendingBlueprint(ClientApplication &frontend, double width, double height,
                               std::string *diagnostic = nullptr);

    bool HandleAction(std::string_view action, ModuleSession *business, double width,
                      double height);
    bool HandleTextEdit(std::string_view action, std::string_view text, ModuleSession *business,
                        double width, double height);
    bool HandleControlValue(const runtime::ControlEdit &edit, ModuleSession *business, double width,
                            double height);

    bool HasPendingUpdate() const noexcept
    {
        return dirty_;
    }

    const lumen::LumenSession &Session() const noexcept
    {
        return session_;
    }

private:
    struct BatchObserver {
        AppHostLumenController *controller{nullptr};

        void operator()(const lumen::BatchDelta &delta) const noexcept
        {
            if (controller && (!delta.dirty_slots.empty() || delta.structure_changed)) {
                controller->dirty_ = true;
            }
        }
    };

    lumen::LumenSession session_;
    bool dirty_{false};
};

} // namespace prism::sdk
