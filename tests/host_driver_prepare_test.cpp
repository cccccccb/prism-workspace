#include "app_host_p.hpp"

#include <EGL/egl.h>
#include <cassert>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <utility>
#include <wayland-client-core.h>

namespace {
struct QueryState {
    const char *extensions{};
    std::size_t calls{};
};

QueryState query;

void BeforeFrontendAndTerminalStates()
{
    query = {"", 0};
    prism::sdk::AppHost host({});
    assert(!host.PrepareDriver());
    assert(query.calls == 0);
    assert(!host.GetStartupStats().driver_preparation_attempted);

    assert(host.PrepareFrontend());
    host.impl_->bound_once = true;
    assert(!host.PrepareDriver());
    assert(query.calls == 0);

    host.Close();
    assert(!host.PrepareDriver());
    assert(query.calls == 0);
}

void ReadyIsIdempotent()
{
    // An empty extension list is still a successful optional client query.
    query = {"", 0};
    prism::sdk::AppHost host({});
    assert(host.PrepareFrontend());
    assert(host.PrepareDriver());
    assert(query.calls == 1);
    const auto prepared = host.GetStartupStats();
    assert(prepared.driver_preparation_attempted && prepared.driver_preparation_ready);

    assert(host.PrepareDriver());
    assert(query.calls == 1);
    assert(host.GetStartupStats().driver_prepare_us == prepared.driver_prepare_us);

    host.Close();
    assert(!host.PrepareDriver());
    assert(query.calls == 1);
}

void OptionalFailurePreservesColdAssignment()
{
    query = {nullptr, 0};
    prism::sdk::AppHost host({});
    assert(host.PrepareFrontend());
    assert(!host.PrepareDriver());
    assert(query.calls == 1);
    const auto failed = host.GetStartupStats();
    assert(failed.driver_preparation_attempted && !failed.driver_preparation_ready);
    assert(!host.GetUiState().failed);

    query.extensions = "EGL_EXT_client_extensions";
    assert(!host.PrepareDriver());
    assert(query.calls == 1);
    assert(host.GetStartupStats().driver_prepare_us == failed.driver_prepare_us);
    assert(host.PrepareFrontend());
    assert(host.Assign(prism::contracts::RequestId{7}, prism::contracts::InstanceId{11}));
    assert(!host.GetUiState().failed);
}

void FrontendFailureRemainsFatal()
{
    query = {"EGL_EXT_client_extensions", 0};
    prism::sdk::HostConfig config;
    config.font_path = "/prism-missing-test-font.ttf";
    prism::sdk::AppHost host(std::move(config));
    assert(!host.PrepareFrontend());
    assert(host.GetUiState().failed);
    assert(!host.PrepareDriver());
    assert(query.calls == 0);
    assert(!host.GetStartupStats().driver_preparation_attempted);
}
} // namespace

// Observe only the optional library preparation boundary. The separate native
// Wayland/V3D tests exercise real context creation and rendering without wraps.
extern "C" const char *__wrap_eglQueryString(EGLDisplay display, EGLint name)
{
    assert(display == EGL_NO_DISPLAY && name == EGL_EXTENSIONS);
    ++query.calls;
    return query.extensions;
}

// Preparation must not acquire a display, connect Wayland or create GPU/WSI
// objects. These guards turn an accidental expansion of its scope into a failure.
extern "C" EGLDisplay __wrap_eglGetDisplay(EGLNativeDisplayType)
{
    std::abort();
}

extern "C" EGLBoolean __wrap_eglInitialize(EGLDisplay, EGLint *, EGLint *)
{
    std::abort();
}

extern "C" EGLContext __wrap_eglCreateContext(EGLDisplay, EGLConfig, EGLContext, const EGLint *)
{
    std::abort();
}

extern "C" EGLSurface __wrap_eglCreateWindowSurface(EGLDisplay, EGLConfig, EGLNativeWindowType,
                                                    const EGLint *)
{
    std::abort();
}

extern "C" wl_display *__wrap_wl_display_connect(const char *)
{
    std::abort();
}

int main()
{
    BeforeFrontendAndTerminalStates();
    ReadyIsIdempotent();
    OptionalFailurePreservesColdAssignment();
    FrontendFailureRemainsFatal();
    std::cout << "Idle driver preparation is optional, idempotent and creates no display/context "
                 "(4 cases)\n";
}
