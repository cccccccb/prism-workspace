#pragma once
#include "client_application_p.hpp"
#include <stdexcept>

namespace prism::tests {
inline void FinishOwnerTaskPreparation(sdk::ClientApplication::Impl &app)
{
    app.PublishFramePacket();
    for (std::size_t turn = 0; app.pending_owner_task && turn < 65536; ++turn) {
        app.ResetUiWorkBudget();
        app.AdvanceOwnerTask();
    }
    if (app.pending_owner_task) {
        throw std::runtime_error("Task fixture did not finish preparation");
    }
    app.ResetUiWorkBudget();
}
} // namespace prism::tests
