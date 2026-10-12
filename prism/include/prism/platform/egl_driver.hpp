#pragma once

namespace prism::platform {

// Resolve the process-local EGL driver libraries through the supported client
// extension query. This creates no display, connection, context or surface.
// False means that the optional query is unavailable; ordinary EGL Open remains
// responsible for validating and initializing the actual rendering device.
bool PrepareEglDriver() noexcept;

} // namespace prism::platform
