#pragma once

#include "prism/contracts/types.hpp"
#include "prism/runtime/frame_build.hpp"
#include "prism/runtime/frame_packet.hpp"
#include "prism/runtime/render_command.hpp"
#include "prism/runtime/render_event.hpp"
#include "prism/runtime/render_worker_lifecycle.hpp"
#include "prism/runtime/ui_load.hpp"
#include "prism/sdk/client_application.hpp"

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>

namespace prism::sdk {
struct ClientRenderBridge;

class ClientFrameCoordinator {
public:
    bool Active() const noexcept;
    bool HasOpportunity() const noexcept;
    std::uint64_t ReprepareCount() const noexcept;

    void BeginOpportunity(ClientApplication::Impl &app,
                          const runtime::FrameOpportunityEvent &event);
    void Advance(ClientApplication::Impl &app);
    void PrepareHeadless(ClientApplication::Impl &app, bool pixels, contracts::BufferSize size,
                         double scale, int configure_count);
    void MarkPreparationRequested() noexcept;
    void Cancel(ClientApplication::Impl &app) noexcept;

private:
    struct PendingFrameBuild {
        std::optional<runtime::FrameOpportunityEvent> opportunity;
        runtime::UiLoadId ui{};
        std::optional<runtime::RenderWorkerGeneration> worker;
        int configure_count{};
        contracts::BufferSize buffer_size{};
        double scale{1.0};
        std::uint64_t theme_generation{};
        std::uint64_t resource_epoch{};
        std::optional<runtime::PopupSurfaceIdentity> popup_configure_identity;
        std::shared_ptr<const runtime::PopupSurfaceRequest> rejected_popup_request;
        bool pixels{};
        bool preparation_requested{};
        bool started{};
        bool needs_pixels{};
        bool sample_build{};
        std::uint64_t animation_sample_now{};
        std::chrono::steady_clock::time_point started_at{};
    };

    static void PushPreparedFrameCommand(ClientRenderBridge &bridge,
                                         runtime::PreparedFrameCommand command);
    static bool ComputeNeedsPixels(const ClientApplication::Impl &app, contracts::BufferSize size,
                                   double scale) noexcept;
    static bool NeedsCapture(const ClientApplication::Impl &app,
                             const PendingFrameBuild &pending) noexcept;
    static bool TargetIdentityChanged(const ClientApplication::Impl &app,
                                      const PendingFrameBuild &pending) noexcept;
    static void RefreshTargetFromApp(const ClientApplication::Impl &app,
                                     PendingFrameBuild &pending) noexcept;
    static std::shared_ptr<const runtime::FramePacket>
    AssembleFramePacket(ClientApplication::Impl &app, const PendingFrameBuild &pending,
                        runtime::FrameBuildPublication &published);

    void RestartPending(ClientApplication::Impl &app);
    bool StartSceneBuild(ClientApplication::Impl &app);
    void SettleOpportunity(ClientApplication::Impl &app, PendingFrameBuild settled);

    std::optional<PendingFrameBuild> pending_;
    std::uint64_t reprepare_count_{};
};
} // namespace prism::sdk
