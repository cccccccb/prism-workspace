#include "prism/core/logging.hpp"
#include "prism/ipc/ipc_server.hpp"
#include "prism/session/readiness.hpp"
#include "prism/wm/compositor.hpp"
#include "prism/wm/layer_type.hpp"
#include "prism/wm/wlr_server.hpp"
#include "prism/wm/wm_options.hpp"
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <signal.h>
#include <string_view>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace prism;

static std::atomic<bool> g_running{true};

static void SigIntHandler(int sig)
{
    (void)sig;
    g_running.store(false);
}

int main(int argc, char *argv[])
{
    std::vector<std::string_view> arguments;
    for (int i = 1; i < argc; ++i) {
        arguments.emplace_back(argv[i]);
    }
    const auto options = wm::ParseWmOptions(arguments);
    if (!options) {
        std::fputs("Usage: prism-wm [--scanout auto|compose] [--control-fd FD] "
                   "[--parent-pid PID]\n",
                   stderr);
        return 2;
    }
    const auto control_fd = options->control_fd;
    const auto parent_pid = options->parent_pid;

    if (parent_pid) {
        if (prctl(PR_SET_PDEATHSIG, SIGTERM) || getppid() != parent_pid) {
            return 1;
        }
    }
    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, SigIntHandler);
    signal(SIGTERM, SigIntHandler);

    PRISM_LOG_INFO("WM-MAIN", "=================================================");
    PRISM_LOG_INFO("WM-MAIN", "     Project Prism Desktop Compositor (wlroots) ");
    PRISM_LOG_INFO("WM-MAIN", "=================================================");

    // 1. Initialize Compositor Engine
    auto wm = std::make_shared<wm::Compositor>();
    if (!wm->Initialize()) {
        return 1;
    }

    // 3. Initialize wlroots Wayland Server Engine (Sway architecture)
    wm::WlrServer server(wm, options->rendering);
    if (!server.Initialize("wayland-prism-0")) {
        PRISM_LOG_ERROR("WM-MAIN", "Failed to initialize Wayland compositor");
        return 1;
    } else {
        setenv("WAYLAND_DISPLAY", server.GetSocketName().c_str(), 1);
        server.Start();
    }

    if (!server.IsRunning()) {
        return 1;
    }
    if (control_fd >= 0) {
        try {
            server.AttachControl(control_fd, parent_pid);
        } catch (const std::exception &error) {
            PRISM_LOG_ERROR("WM-MAIN", "%s", error.what());
            return 1;
        }
    }
    if (g_running.load()) {
        (void)prism::session::NotifyServiceReady();
        PRISM_LOG_INFO("WM-MAIN", "=========================================================");
        PRISM_LOG_INFO("WM-MAIN", "  PrismWM Compositor is now running persistently (Active)");
        PRISM_LOG_INFO("WM-MAIN", "  Wayland Display Socket: %s", server.GetSocketName().c_str());
        PRISM_LOG_INFO("WM-MAIN", "  IPC Control Socket:     %s",
                       server.GetIpcServer() ? server.GetIpcServer()->GetSocketPath().c_str()
                                             : "N/A");
        PRISM_LOG_INFO("WM-MAIN", "  Frame Rate: Dynamic VSync-driven Native Pipeline    ");
        PRISM_LOG_INFO("WM-MAIN", "  Press Ctrl+C (SIGINT) to terminate Window Manager.     ");
        PRISM_LOG_INFO("WM-MAIN", "=========================================================");

        // Sway architecture: pure event-driven dispatching.
        // Rendering and animations are driven at the display's native refresh rate in
        // HandleOutputFrame.
        while (g_running.load() && server.ControlHealthy()) {
            server.RunEventLoopIteration(100);
        }
    }

    PRISM_LOG_INFO("WM-MAIN", "Received stop signal -> Shutting down Compositor...");
    server.Stop();

    PRISM_LOG_INFO("WM-MAIN", "Multi-Window Compositor execution completed cleanly.");
    return server.ControlHealthy() ? 0 : 1;
}
