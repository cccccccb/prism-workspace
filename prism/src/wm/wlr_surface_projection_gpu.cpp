#include "wlr_surface_projection_p.hpp"

namespace prism::wm::projection_detail {

ContextScope::ContextScope(wlr_renderer *renderer)
{
    auto *egl = wlr_gles2_renderer_get_egl(renderer);
    display = wlr_egl_get_display(egl);
    current = eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, wlr_egl_get_context(egl));
}

ContextScope::~ContextScope()
{
    if (!current) {
        return;
    }
    if (old_display != EGL_NO_DISPLAY) {
        eglMakeCurrent(old_display, old_draw, old_read, old_context);
    } else {
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    }
}

Buffer::~Buffer()
{
    if (texture) {
        wlr_texture_destroy(texture);
    }
    if (buffer) {
        if (leased) {
            wlr_buffer_unlock(buffer);
        } else {
            wlr_buffer_drop(buffer);
        }
    }
}

Leaf::~Leaf()
{
    if (owned_texture && texture) {
        wlr_texture_destroy(texture);
    }
    if (buffer) {
        wlr_buffer_unlock(buffer);
    }
}

bool Bounded(contracts::LogicalRect bounds) noexcept
{
    return std::isfinite(bounds.x) && std::isfinite(bounds.y) && std::abs(bounds.x) < 1e8 &&
           std::abs(bounds.y) < 1e8 && std::isfinite(bounds.width) &&
           std::isfinite(bounds.height) && bounds.width > 0 && bounds.height > 0 &&
           bounds.width <= 4096 && bounds.height <= 4096 &&
           bounds.width * bounds.height <= 4'194'304;
}

contracts::LogicalRect Rounded(contracts::LogicalRect bounds) noexcept
{
    const double x = std::floor(bounds.x);
    const double y = std::floor(bounds.y);
    return {x, y, std::ceil(bounds.x + bounds.width) - x, std::ceil(bounds.y + bounds.height) - y};
}

void GlobalPosition(wlr_scene_node *node, int &x, int &y)
{
    x = y = 0;
    while (node) {
        x += node->x;
        y += node->y;
        node = node->parent ? &node->parent->node : nullptr;
    }
}

bool RejectInput(wlr_scene_buffer *, double *, double *)
{
    return false;
}

namespace {
GLuint Shader(GLenum type, const char *source)
{
    const auto shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint compiled{};
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (!compiled) {
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

constexpr const char *vertex_shader = R"(
attribute vec2 position;
uniform mat3 projection;
uniform vec4 source_box;
uniform vec4 output_box;
varying vec2 uv;
void main() {
    vec2 source = source_box.xy + position * source_box.zw;
    vec3 mapped = projection * vec3(source, 1.0);
    vec2 clip = (mapped.xy - output_box.xy * mapped.z) * 2.0 / output_box.zw - mapped.z;
    gl_Position = vec4(clip, 0.0, mapped.z);
    uv = position;
})";

constexpr const char *fragment_shader = R"(
precision mediump float;
uniform sampler2D image;
uniform float opacity;
varying vec2 uv;
void main() { gl_FragColor = texture2D(image, uv) * opacity; }
)";
} // namespace

GLuint CreateProgram()
{
    const auto vertex = Shader(GL_VERTEX_SHADER, vertex_shader);
    const auto fragment = Shader(GL_FRAGMENT_SHADER, fragment_shader);
    if (!vertex || !fragment) {
        if (vertex) {
            glDeleteShader(vertex);
        }
        if (fragment) {
            glDeleteShader(fragment);
        }
        return 0;
    }

    const auto program = glCreateProgram();
    glAttachShader(program, vertex);
    glAttachShader(program, fragment);
    glBindAttribLocation(program, 0, "position");
    glLinkProgram(program);
    glDeleteShader(vertex);
    glDeleteShader(fragment);
    GLint linked{};
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (!linked) {
        glDeleteProgram(program);
        return 0;
    }
    return program;
}

struct CachedProgram {
    wlr_renderer *renderer{};
    ProgramHandle handle{};
    wl_listener destroy{};

    ~CachedProgram()
    {
        wl_list_remove(&destroy.link);
        if (handle.program && renderer) {
            ContextScope context(renderer);
            if (context.current) {
                glDeleteProgram(handle.program);
            }
        }
    }

    static std::vector<std::unique_ptr<CachedProgram>> &Cache()
    {
        static std::vector<std::unique_ptr<CachedProgram>> entries;
        return entries;
    }

    static void RendererGone(wl_listener *listener, void *)
    {
        auto &entries = Cache();
        for (auto it = entries.begin(); it != entries.end(); ++it) {
            if (&(*it)->destroy == listener) {
                (*it)->renderer = nullptr;
                (*it)->handle.program = 0;
                entries.erase(it);
                return;
            }
        }
    }
};

ProgramHandle AcquireProgram(wlr_renderer *renderer)
{
    if (!renderer || !wlr_renderer_is_gles2(renderer)) {
        return {};
    }
    auto &entries = CachedProgram::Cache();
    for (const auto &entry : entries) {
        if (entry->renderer == renderer && entry->handle.program != 0) {
            return entry->handle;
        }
    }

    ContextScope context(renderer);
    if (!context.current) {
        return {};
    }
    const GLuint program = CreateProgram();
    if (!program) {
        return {};
    }

    auto entry = std::make_unique<CachedProgram>();
    entry->renderer = renderer;
    entry->handle.program = program;
    entry->handle.image_location = glGetUniformLocation(program, "image");
    entry->handle.opacity_location = glGetUniformLocation(program, "opacity");
    entry->handle.source_box_location = glGetUniformLocation(program, "source_box");
    entry->handle.output_box_location = glGetUniformLocation(program, "output_box");
    entry->handle.projection_location = glGetUniformLocation(program, "projection");
    wl_list_init(&entry->destroy.link);
    entry->destroy.notify = CachedProgram::RendererGone;
    wl_signal_add(&renderer->events.destroy, &entry->destroy);
    const ProgramHandle handle = entry->handle;
    entries.push_back(std::move(entry));
    return handle;
}

} // namespace prism::wm::projection_detail

namespace prism::wm {

bool SurfaceProjection::Impl::Initialize()
{
    if (!renderer || !allocator || !wlr_renderer_is_gles2(renderer)) {
        return false;
    }
    if (program) {
        return true;
    }

    const auto handle = projection_detail::AcquireProgram(renderer);
    program = handle.program;
    image_location = handle.image_location;
    opacity_location = handle.opacity_location;
    source_box_location = handle.source_box_location;
    output_box_location = handle.output_box_location;
    projection_location = handle.projection_location;
    return program != 0;
}

std::unique_ptr<projection_detail::Buffer> SurfaceProjection::Impl::Allocate(int width, int height,
                                                                             bool project)
{
    bool allocated{};
    auto &pool = project ? project_pool : group_pool;
    auto lease = pool.Acquire(renderer, allocator, width, height, project, allocated);
    counters.allocations += allocated;
    return lease;
}

bool SurfaceProjection::Impl::Project(const contracts::ProjectiveTransform &transform,
                                      contracts::LogicalRect bounds)
{
    if (!source || !source->texture || !wlr_texture_is_gles2(source->texture)) {
        return false;
    }
    wlr_gles2_texture_attribs attrib{};
    wlr_gles2_texture_get_attribs(source->texture, &attrib);
    if (attrib.target != GL_TEXTURE_2D) {
        return false;
    }

    const int phys_w = std::max(1, int(std::lround(bounds.width * render_scale)));
    const int phys_h = std::max(1, int(std::lround(bounds.height * render_scale)));
    auto output = Allocate(phys_w, phys_h, true);
    if (!output) {
        return false;
    }
    projection_detail::ContextScope context(renderer);
    if (!context.current) {
        return false;
    }
    ++counters.projection_pass_attempts;
    auto *pass = wlr_renderer_begin_buffer_pass(renderer, output->buffer, nullptr);
    if (!pass) {
        return false;
    }

    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    // Rasterize at output physical density into the valid lower-left GL rectangle.
    // Scene texture coordinates use the same buffer origin; crop padding below.
    glViewport(0, 0, phys_w, phys_h);
    glUseProgram(program);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, attrib.tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glUniform1i(image_location, 0);
    glUniform1f(opacity_location, candidate.plane.opacity);
    glUniform4f(source_box_location, source_bounds.x, source_bounds.y, source_bounds.width,
                source_bounds.height);
    glUniform4f(output_box_location, bounds.x, bounds.y, bounds.width, bounds.height);
    std::array<GLfloat, 9> matrix{};
    for (std::size_t row = 0; row < 3; ++row) {
        for (std::size_t column = 0; column < 3; ++column) {
            matrix[column * 3 + row] = transform.values[row * 3 + column];
        }
    }
    glUniformMatrix3fv(projection_location, 1, GL_FALSE, matrix.data());
    static constexpr GLfloat quad[]{0, 0, 1, 0, 0, 1, 1, 1};
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisableVertexAttribArray(0);
    glUseProgram(0);
    glBindTexture(GL_TEXTURE_2D, 0);
    const bool gl_ok = glGetError() == GL_NO_ERROR;
    if (!wlr_render_pass_submit(pass) || !gl_ok) {
        return false;
    }

    int parent_x{}, parent_y{};
    projection_detail::GlobalPosition(&proxy->node.parent->node, parent_x, parent_y);
    wlr_scene_node_set_position(&proxy->node, int(bounds.x) - parent_x, int(bounds.y) - parent_y);
    // Full replacement damages both old and new bounds through the scene API.
    const wlr_fbox crop{0, 0, double(phys_w), double(phys_h)};
    wlr_scene_buffer_set_source_box(proxy, &crop);
    wlr_scene_buffer_set_dest_size(proxy, int(bounds.width), int(bounds.height));
    wlr_scene_buffer_set_opacity(proxy, 1);
    wlr_scene_buffer_set_buffer(proxy, output->buffer);
    project_pool.Submitted(output->buffer);
    result = std::move(output);
    ++counters.projection_passes;
    counters.projection_pixels += std::uint64_t(phys_w) * std::uint64_t(phys_h);
    return true;
}

} // namespace prism::wm
