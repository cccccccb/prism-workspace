#include "prism/platform/egl_driver.hpp"

#include <EGL/egl.h>

namespace prism::platform {

bool PrepareEglDriver() noexcept
{
    return eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS) != nullptr;
}

} // namespace prism::platform
