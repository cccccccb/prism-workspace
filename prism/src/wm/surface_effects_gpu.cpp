#include "surface_effects_internal.hpp"

namespace prism::wm {
namespace {
void Scissor(const effects::PixelRegion *repair)
{
    if (repair) {
        // The custom fullscreen shaders use uv.y == framebuffer y / height.
        glEnable(GL_SCISSOR_TEST);
        glScissor(repair->x, repair->y, repair->width, repair->height);
    } else {
        glDisable(GL_SCISSOR_TEST);
    }
}
} // namespace

std::unique_ptr<Buffer> SurfaceEffects::Impl::Allocate(int width, int height)
{
    ++counters.allocation_attempts;
    auto fail = [this]() {
        ++counters.allocation_failures;
        return std::unique_ptr<Buffer>{};
    };

    auto *formats = wlr_renderer_get_texture_formats(renderer, allocator->buffer_caps);
    auto *fmt = wlr_drm_format_set_get(formats, DRM_FORMAT_ARGB8888);
    if (!fmt) {
        return fail();
    }
    auto result = std::make_unique<Buffer>();
    bool reused{};
    result->buffer = storage->Acquire(width, height, fmt, reused);
    if (!result->buffer) {
        return fail();
    }

    // Initialize imported render target before creating its sampling texture.
    auto *pass = wlr_renderer_begin_buffer_pass(renderer, result->buffer, nullptr);
    if (!pass) {
        return fail();
    }
    wlr_render_rect_options clear{};
    clear.box = {0, 0, width, height};
    clear.blend_mode = WLR_RENDER_BLEND_MODE_NONE;
    wlr_render_pass_add_rect(pass, &clear);
    if (!wlr_render_pass_submit(pass)) {
        return fail();
    }

    result->texture = wlr_texture_from_buffer(renderer, result->buffer);
    if (!result->texture) {
        return fail();
    }
    result->storage = storage;
    if (!reused) {
        ++counters.allocated_buffers;
    }
    return result;
}

void SurfaceEffects::Impl::Uniforms::Load(GLuint program)
{
    if (!program) {
        return;
    }
    image = glGetUniformLocation(program, "image");
    contour_mask = glGetUniformLocation(program, "contour_mask");
    contour_enabled = glGetUniformLocation(program, "contour_enabled");
    size = glGetUniformLocation(program, "size");
    image_uv_scale = glGetUniformLocation(program, "image_uv_scale");
    box = glGetUniformLocation(program, "box");
    radius = glGetUniformLocation(program, "radius");
    shadow = glGetUniformLocation(program, "shadow");
    blur_enabled = glGetUniformLocation(program, "blur_enabled");
    border_width = glGetUniformLocation(program, "border_width");
    border_color = glGetUniformLocation(program, "border_color");
    shadow_color = glGetUniformLocation(program, "shadow_color");
    shadow_offset = glGetUniformLocation(program, "shadow_offset");
    step_size = glGetUniformLocation(program, "step_size");
}

bool SurfaceEffects::Impl::Draw(Buffer &target, Buffer *source, GLuint program, int width,
                                int height, const Region *region, double origin_x, double origin_y,
                                const contracts::ThemeDecoration *decoration, Paint *paint,
                                const effects::PixelRegion *repair)
{
    ++counters.material_pass_attempts;
    if (region && region->contour) {
        if (!paint || !paint->mask || !paint->mask->texture) {
            ++counters.mask_failures;
            return false;
        }
    }

    auto *pass = wlr_renderer_begin_buffer_pass(renderer, target.buffer, nullptr);
    if (!pass) {
        return false;
    }
    wlr_gles2_texture_attribs attrib{};
    if (source) {
        wlr_gles2_texture_get_attribs(source->texture, &attrib);
    }
    if (source && attrib.target != GL_TEXTURE_2D) {
        wlr_render_pass_submit(pass);
        return false;
    }

    const auto &uniforms = program == material ? material_uniforms : decoration_uniforms;
    glUseProgram(program);
    glDisable(GL_BLEND);
    Scissor(repair);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glActiveTexture(GL_TEXTURE0);
    if (source) {
        glBindTexture(GL_TEXTURE_2D, attrib.tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glUniform1i(uniforms.image, 0);
    }
    if (region) {
        const bool contour = region->contour.has_value();
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, contour ? paint->mask->texture : 0);
        glUniform1i(uniforms.contour_mask, 1);
        glUniform1f(uniforms.contour_enabled, contour ? 1 : 0);
        glActiveTexture(GL_TEXTURE0);
        glUniform2f(uniforms.size, width, height);
        glUniform2f(uniforms.image_uv_scale,
                    source ? double(width) / (2 * source->buffer->width) : 1,
                    source ? double(height) / (2 * source->buffer->height) : 1);
        glUniform4f(uniforms.box, origin_x, origin_y, region->bounds.width, region->bounds.height);
        glUniform1f(uniforms.radius, std::min({region->corner_radius, region->bounds.width / 2,
                                               region->bounds.height / 2}));
        glUniform1f(uniforms.shadow, decoration ? decoration->shadow_blur : 0);
        glUniform1f(uniforms.blur_enabled, region->blur_radius > 0 ? 1 : 0);
        const auto border = decoration ? decoration->border : contracts::Color{};
        glUniform1f(uniforms.border_width, decoration ? decoration->border_width : 0);
        glUniform4f(uniforms.border_color, border.r / 255.f, border.g / 255.f, border.b / 255.f,
                    decoration ? border.a / 255.f : 0);
        const auto shade = decoration ? decoration->shadow : contracts::Color{};
        glUniform4f(uniforms.shadow_color, shade.r / 255.f, shade.g / 255.f, shade.b / 255.f,
                    shade.a / 255.f);
        glUniform1f(uniforms.shadow_offset, decoration ? decoration->shadow_y : 0);
    }

    static const GLfloat quad[]{0, 0, 1, 0, 0, 1, 1, 1};
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisableVertexAttribArray(0);
    glDisable(GL_SCISSOR_TEST);

    glUseProgram(0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);

    bool ok = glGetError() == GL_NO_ERROR;
    const bool submitted = wlr_render_pass_submit(pass) && ok;
    if (submitted) {
        ++counters.material_passes;
        counters.material_pixels += repair ? repair->Area() : std::uint64_t(width) * height;
    }
    return submitted;
}

bool SurfaceEffects::Impl::Blur(Buffer &target, Buffer &source, double radius, bool horizontal,
                                const effects::PixelRegion *repair)
{
    ++counters.blur_pass_attempts;
    auto *pass = wlr_renderer_begin_buffer_pass(renderer, target.buffer, nullptr);
    if (!pass) {
        return false;
    }
    wlr_gles2_texture_attribs attr{};
    wlr_gles2_texture_get_attribs(source.texture, &attr);
    if (attr.target != GL_TEXTURE_2D) {
        wlr_render_pass_submit(pass);
        return false;
    }

    glUseProgram(blur);
    glDisable(GL_BLEND);
    Scissor(repair);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, attr.tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glUniform1i(blur_uniforms.image, 0);
    // Two separable passes at half resolution; sample footprint is logical.
    glUniform2f(blur_uniforms.step_size, horizontal ? radius / (6.46 * source.buffer->width) : 0,
                horizontal ? 0 : radius / (6.46 * source.buffer->height));

    static const GLfloat quad[]{0, 0, 1, 0, 0, 1, 1, 1};
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisableVertexAttribArray(0);
    glDisable(GL_SCISSOR_TEST);

    glUseProgram(0);
    glBindTexture(GL_TEXTURE_2D, 0);

    bool ok = glGetError() == GL_NO_ERROR;
    const bool submitted = wlr_render_pass_submit(pass) && ok;
    if (submitted) {
        ++counters.blur_passes;
        counters.blur_pixels +=
            repair ? repair->Area() : std::uint64_t(target.buffer->width) * target.buffer->height;
    }
    return submitted;
}

} // namespace prism::wm
