#pragma once

#include <EGL/egl.h>
#include <GLES2/gl2.h>

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>

struct wlr_renderer;

namespace prism::wm::gl {

struct AttribBinding {
    GLuint index{0};
    const char *name{nullptr};
};

// RAII EGL context guard for compositor GLES2 offscreen passes.
class ContextScope {
public:
    explicit ContextScope(wlr_renderer *renderer);
    ~ContextScope();

    ContextScope(const ContextScope &) = delete;
    ContextScope &operator=(const ContextScope &) = delete;

    bool IsCurrent() const noexcept
    {
        return current_;
    }

private:
    EGLDisplay old_display_{EGL_NO_DISPLAY};
    EGLContext old_context_{EGL_NO_CONTEXT};
    EGLSurface old_draw_{EGL_NO_SURFACE};
    EGLSurface old_read_{EGL_NO_SURFACE};
    EGLDisplay display_{EGL_NO_DISPLAY};
    bool current_{false};
};

std::filesystem::path ResolveShaderDir();
std::optional<std::string> LoadShaderSource(std::string_view filename);

GLuint CompileShaderFromFile(GLenum type, std::string_view filename, std::string_view prefix = {});
GLuint LinkProgramFromFiles(std::string_view vertex_file, std::string_view fragment_file,
                            std::string_view fragment_prefix = {},
                            std::span<const AttribBinding> attribs = {});

} // namespace prism::wm::gl
