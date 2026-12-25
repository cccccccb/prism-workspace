#include "gl_shader_program.hpp"

#include "prism/core/logging.hpp"

extern "C" {
#include <wlr/render/egl.h>
#include <wlr/render/gles2.h>
}

#include <array>
#include <cstdlib>
#include <fstream>
#include <limits.h>
#include <sstream>
#include <unistd.h>

namespace prism::wm::gl {

namespace {

constexpr std::size_t kMaxShaderFileBytes = 64U * 1024U;

bool IsDirectory(const std::filesystem::path &path) noexcept
{
    std::error_code ec;
    return !path.empty() && std::filesystem::is_directory(path, ec);
}

std::filesystem::path ExecutableDir()
{
    std::array<char, PATH_MAX> buf{};
    const ssize_t len = ::readlink("/proc/self/exe", buf.data(), buf.size() - 1U);
    if (len <= 0) {
        return {};
    }
    return std::filesystem::path(std::string_view(buf.data(), static_cast<std::size_t>(len)))
        .parent_path();
}

} // namespace

ContextScope::ContextScope(wlr_renderer *renderer)
    : old_display_(eglGetCurrentDisplay()), old_context_(eglGetCurrentContext()),
      old_draw_(eglGetCurrentSurface(EGL_DRAW)), old_read_(eglGetCurrentSurface(EGL_READ))
{
    if (!renderer || !wlr_renderer_is_gles2(renderer)) {
        return;
    }

    auto *egl = wlr_gles2_renderer_get_egl(renderer);
    display_ = wlr_egl_get_display(egl);
    current_ = eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, wlr_egl_get_context(egl));
}

ContextScope::~ContextScope()
{
    if (!current_) {
        return;
    }

    if (old_display_ != EGL_NO_DISPLAY) {
        eglMakeCurrent(old_display_, old_draw_, old_read_, old_context_);
    } else {
        eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    }
}

std::filesystem::path ResolveShaderDir()
{
    if (const char *env = std::getenv("PRISM_SHADER_DIR"); env && env[0] != '\0') {
        std::filesystem::path env_dir(env);
        if (IsDirectory(env_dir)) {
            return env_dir;
        }
    }

    if (const auto exe_dir = ExecutableDir(); !exe_dir.empty()) {
        const auto rel = exe_dir.parent_path() / "share" / "prism" / "shaders";
        if (IsDirectory(rel)) {
            return rel;
        }
    }

#ifdef PRISM_INSTALL_SHADER_DIR
    {
        const std::filesystem::path installed(PRISM_INSTALL_SHADER_DIR);
        if (IsDirectory(installed)) {
            return installed;
        }
    }
#endif

#ifdef PRISM_SOURCE_SHADER_DIR
    {
        const std::filesystem::path source_dir(PRISM_SOURCE_SHADER_DIR);
        if (IsDirectory(source_dir)) {
            return source_dir;
        }
    }
#endif

    return {};
}

std::optional<std::string> LoadShaderSource(std::string_view filename)
{
    if (filename.empty() || filename.find('/') != std::string_view::npos ||
        filename.find('\\') != std::string_view::npos ||
        filename.find("..") != std::string_view::npos) {
        PRISM_LOG_ERROR("WM-GL", "Rejected unsafe shader filename: %.*s",
                        static_cast<int>(filename.size()), filename.data());
        return std::nullopt;
    }

    const auto dir = ResolveShaderDir();
    if (dir.empty()) {
        PRISM_LOG_ERROR("WM-GL", "No shader directory found when loading %.*s",
                        static_cast<int>(filename.size()), filename.data());
        return std::nullopt;
    }

    const auto full_path = dir / filename;
    std::error_code ec;
    const auto file_size = std::filesystem::file_size(full_path, ec);
    if (ec || file_size == 0U || file_size > kMaxShaderFileBytes) {
        PRISM_LOG_ERROR("WM-GL", "Shader file missing or invalid size: %s",
                        full_path.string().c_str());
        return std::nullopt;
    }

    std::ifstream in(full_path, std::ios::binary);
    if (!in) {
        PRISM_LOG_ERROR("WM-GL", "Failed to open shader file: %s", full_path.string().c_str());
        return std::nullopt;
    }

    std::ostringstream oss;
    oss << in.rdbuf();
    return oss.str();
}

GLuint CompileShaderFromFile(GLenum type, std::string_view filename, std::string_view prefix)
{
    const auto source = LoadShaderSource(filename);
    if (!source) {
        return 0;
    }

    const GLuint id = glCreateShader(type);
    if (!id) {
        return 0;
    }

    const std::string_view src_view(*source);
    std::string_view header;
    std::string_view body = src_view;
    if (src_view.starts_with("#version")) {
        const std::size_t nl = src_view.find('\n');
        if (nl != std::string_view::npos) {
            header = src_view.substr(0, nl + 1U);
            body = src_view.substr(nl + 1U);
        }
    }

    std::array<const char *, 3> parts = {header.empty() ? "" : header.data(),
                                         prefix.empty() ? "" : prefix.data(), body.data()};
    std::array<GLint, 3> lengths = {static_cast<GLint>(header.size()),
                                    static_cast<GLint>(prefix.size()),
                                    static_cast<GLint>(body.size())};
    glShaderSource(id, 3, parts.data(), lengths.data());
    glCompileShader(id);

    GLint success = 0;
    glGetShaderiv(id, GL_COMPILE_STATUS, &success);
    if (!success) {
        std::array<char, 512> log{};
        glGetShaderInfoLog(id, static_cast<GLsizei>(log.size()), nullptr, log.data());
        PRISM_LOG_ERROR("WM-GL", "Shader compile failed (%.*s): %s",
                        static_cast<int>(filename.size()), filename.data(), log.data());
        glDeleteShader(id);
        return 0;
    }
    return id;
}

GLuint LinkProgramFromFiles(std::string_view vertex_file, std::string_view fragment_file,
                            std::string_view fragment_prefix,
                            std::span<const AttribBinding> attribs)
{
    const GLuint vert = CompileShaderFromFile(GL_VERTEX_SHADER, vertex_file);
    const GLuint frag = CompileShaderFromFile(GL_FRAGMENT_SHADER, fragment_file, fragment_prefix);
    if (!vert || !frag) {
        if (vert) {
            glDeleteShader(vert);
        }
        if (frag) {
            glDeleteShader(frag);
        }
        return 0;
    }

    const GLuint program = glCreateProgram();
    if (!program) {
        glDeleteShader(vert);
        glDeleteShader(frag);
        return 0;
    }

    glAttachShader(program, vert);
    glAttachShader(program, frag);
    for (const auto &attr : attribs) {
        if (attr.name) {
            glBindAttribLocation(program, attr.index, attr.name);
        }
    }
    glLinkProgram(program);
    glDeleteShader(vert);
    glDeleteShader(frag);

    GLint linked = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (!linked) {
        std::array<char, 512> log{};
        glGetProgramInfoLog(program, static_cast<GLsizei>(log.size()), nullptr, log.data());
        PRISM_LOG_ERROR("WM-GL", "Program link failed (%.*s + %.*s): %s",
                        static_cast<int>(vertex_file.size()), vertex_file.data(),
                        static_cast<int>(fragment_file.size()), fragment_file.data(), log.data());
        glDeleteProgram(program);
        return 0;
    }
    return program;
}

} // namespace prism::wm::gl
