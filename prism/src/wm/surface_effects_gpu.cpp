#include "surface_effects_internal.hpp"

#include <array>

namespace prism::wm {
namespace {

std::uint64_t Fnv1aMix(std::uint64_t hash, const void *ptr, std::size_t size) noexcept
{
    const auto *bytes = static_cast<const unsigned char *>(ptr);
    while (size--) {
        hash ^= *bytes++;
        hash *= 1099511628211ULL;
    }
    return hash;
}

std::uint64_t MixRimIntoBackdropHash(std::uint64_t base_hash, const PrismRimParams &rim) noexcept
{
    if (rim.intensity <= effect_detail::kRimEpsilon) {
        return base_hash;
    }
    std::uint64_t hash = base_hash;
    const int q_intensity = static_cast<int>(std::lround(rim.intensity * 1000.0f));
    const int q_phase = static_cast<int>(std::lround(rim.phase * 1000.0f));
    hash = Fnv1aMix(hash, &q_intensity, sizeof(q_intensity));
    hash = Fnv1aMix(hash, &q_phase, sizeof(q_phase));
    hash = Fnv1aMix(hash, &rim.c0, sizeof(rim.c0));
    hash = Fnv1aMix(hash, &rim.c1, sizeof(rim.c1));
    hash = Fnv1aMix(hash, &rim.c2, sizeof(rim.c2));
    hash = Fnv1aMix(hash, &rim.c3, sizeof(rim.c3));
    return hash;
}

struct RimRingStrips {
    std::array<effects::PixelRegion, 4> rects{};
    std::size_t count{0};

    std::uint64_t Area() const noexcept
    {
        std::uint64_t total = 0;
        for (std::size_t i = 0; i < count; ++i) {
            total += rects[i].Area();
        }
        return total;
    }
};

void PushRingStrip(RimRingStrips &strips, int x, int y, int rw, int rh) noexcept
{
    if (rw > 0 && rh > 0 && strips.count < strips.rects.size()) {
        strips.rects[strips.count++] = {x, y, rw, rh};
    }
}

RimRingStrips BuildRimRingStrips(const Paint &paint) noexcept
{
    RimRingStrips strips;
    const int w = paint.width;
    const int h = paint.height;
    const double outer = std::ceil(effect_detail::kRimHaloExtent) + 2.0;
    const double radius =
        std::min({paint.last_region.corner_radius, paint.last_region.bounds.width * 0.5,
                  paint.last_region.bounds.height * 0.5});
    const double inner =
        std::ceil(std::max(paint.last_style.border_width, 1.8) + radius * 0.35 + 3.0);

    const int ox0 = std::clamp(int(std::floor(paint.last_local_x - outer)), 0, w);
    const int oy0 = std::clamp(int(std::floor(paint.last_local_y - outer)), 0, h);
    const int ox1 = std::clamp(
        int(std::ceil(paint.last_local_x + paint.last_region.bounds.width + outer)), ox0, w);
    const int oy1 = std::clamp(
        int(std::ceil(paint.last_local_y + paint.last_region.bounds.height + outer)), oy0, h);

    const int ix0 = std::clamp(int(std::ceil(paint.last_local_x + inner)), ox0, ox1);
    const int iy0 = std::clamp(int(std::ceil(paint.last_local_y + inner)), oy0, oy1);
    const int ix1 = std::clamp(
        int(std::floor(paint.last_local_x + paint.last_region.bounds.width - inner)), ix0, ox1);
    const int iy1 = std::clamp(
        int(std::floor(paint.last_local_y + paint.last_region.bounds.height - inner)), iy0, oy1);

    if (ix1 <= ix0 || iy1 <= iy0) {
        PushRingStrip(strips, ox0, oy0, ox1 - ox0, oy1 - oy0);
        return strips;
    }

    PushRingStrip(strips, ox0, oy0, ox1 - ox0, iy0 - oy0);
    PushRingStrip(strips, ox0, iy1, ox1 - ox0, oy1 - iy1);
    PushRingStrip(strips, ox0, iy0, ix0 - ox0, iy1 - iy0);
    PushRingStrip(strips, ix1, iy0, ox1 - ix1, iy1 - iy0);
    return strips;
}

void CommitPaintRingDamage(Paint &paint, const RimRingStrips &strips) noexcept
{
    if (strips.count == 0) {
        wlr_scene_buffer_set_buffer(paint.node, paint.result->buffer);
        return;
    }
    pixman_region32_t damage;
    pixman_region32_init(&damage);
    for (std::size_t i = 0; i < strips.count; ++i) {
        const auto &r = strips.rects[i];
        pixman_region32_union_rect(&damage, &damage, r.x, r.y, r.width, r.height);
    }
    wlr_scene_buffer_set_buffer_with_damage(paint.node, paint.result->buffer, &damage);
    pixman_region32_fini(&damage);
}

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

void SurfaceEffects::Impl::KawaseUniforms::Load(GLuint program)
{
    if (!program) {
        return;
    }
    image = glGetUniformLocation(program, "image");
    halfpixel = glGetUniformLocation(program, "halfpixel");
    offset = glGetUniformLocation(program, "offset");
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
    rim_intensity = glGetUniformLocation(program, "rim_intensity");
    rim_phase = glGetUniformLocation(program, "rim_phase");
    rim_c0 = glGetUniformLocation(program, "rim_c0");
    rim_c1 = glGetUniformLocation(program, "rim_c1");
    rim_c2 = glGetUniformLocation(program, "rim_c2");
    rim_c3 = glGetUniformLocation(program, "rim_c3");
}

bool SurfaceEffects::Impl::Draw(Buffer &target, Buffer *source, GLuint program, int width,
                                int height, const Region *region, double origin_x, double origin_y,
                                const contracts::ThemeDecoration *decoration, Paint *paint,
                                std::span<const effects::PixelRegion> repairs,
                                const PrismRimParams *rim)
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
        const float intensity = (decoration && rim) ? rim->intensity : 0.0f;
        const float phase = (decoration && rim) ? rim->phase : 0.0f;
        glUniform1f(uniforms.rim_intensity, intensity);
        glUniform1f(uniforms.rim_phase, phase);
        if (rim && intensity > 0.001f) {
            glUniform3f(uniforms.rim_c0, rim->c0.r / 255.f, rim->c0.g / 255.f, rim->c0.b / 255.f);
            glUniform3f(uniforms.rim_c1, rim->c1.r / 255.f, rim->c1.g / 255.f, rim->c1.b / 255.f);
            glUniform3f(uniforms.rim_c2, rim->c2.r / 255.f, rim->c2.g / 255.f, rim->c2.b / 255.f);
            glUniform3f(uniforms.rim_c3, rim->c3.r / 255.f, rim->c3.g / 255.f, rim->c3.b / 255.f);
        }
    }

    static const GLfloat quad[]{0, 0, 1, 0, 0, 1, 1, 1};
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
    std::uint64_t shaded_pixels = 0;
    if (repairs.empty()) {
        glDisable(GL_SCISSOR_TEST);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        shaded_pixels = std::uint64_t(width) * std::uint64_t(height);
    } else {
        glEnable(GL_SCISSOR_TEST);
        for (const auto &rect : repairs) {
            if (rect.width <= 0 || rect.height <= 0) {
                continue;
            }
            glScissor(rect.x, rect.y, rect.width, rect.height);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            shaded_pixels += rect.Area();
        }
    }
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
        counters.material_pixels += shaded_pixels;
    }
    return submitted;
}

bool SurfaceEffects::Impl::KawasePass(Buffer &target, Buffer &source, GLuint program,
                                      const KawaseUniforms &uniforms, float offset,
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

    glUseProgram(program);
    glDisable(GL_BLEND);
    Scissor(repair);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, attr.tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glUniform1i(uniforms.image, 0);
    glUniform2f(uniforms.halfpixel, 0.5f / static_cast<float>(source.buffer->width),
                0.5f / static_cast<float>(source.buffer->height));
    glUniform1f(uniforms.offset, offset);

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

std::optional<SurfaceEffects::UpdateResult>
SurfaceEffects::Impl::UpdateRimOnlyFastPath(std::span<WlrXdgView *const> views,
                                            const contracts::ThemeSnapshot *theme)
{
    const effect_detail::AuroraPalette palette = effect_detail::ResolveAuroraPalette(theme);
    UpdateResult result{true, false};

    for (auto *view : views) {
        if (!view || view->dialog || !view->mapped || !view->visible || view->presentation) {
            continue;
        }

        const auto found = paints.find(view->toplevel->base->surface);
        if (found == paints.end()) {
            if (view->prism_rim_intensity > effect_detail::kRimEpsilon) {
                return std::nullopt;
            }
            continue;
        }

        const bool want_rim = view->prism_rim_intensity > effect_detail::kRimEpsilon;
        for (auto &paint_ptr : found->second) {
            auto &paint = *paint_ptr;
            if (!paint.last_is_decoration || (!want_rim && !paint.had_rim)) {
                continue;
            }
            if (!paint.valid || !paint.result || !paint.node ||
                (paint.last_region.blur_radius > 0 && !paint.mip_chain[0])) {
                return std::nullopt;
            }

            const double base_extent =
                std::max(paint.last_style.border_width,
                         paint.last_style.shadow_blur + std::abs(paint.last_style.shadow_y));
            if (want_rim != paint.had_rim && base_extent < effect_detail::kRimHaloExtent) {
                return std::nullopt;
            }

            const PrismRimParams rim = effect_detail::BuildViewRimParams(view, palette);
            const std::uint64_t next_key = MixRimIntoBackdropHash(paint.backdrop_key, rim);
            if (next_key == paint.key) {
                ++counters.cache_hits;
                continue;
            }

            ++counters.cache_misses;
            const bool backdrop = paint.last_region.blur_radius > 0;
            const RimRingStrips strips = BuildRimRingStrips(paint);
            const std::span<const effects::PixelRegion> strip_span(strips.rects.data(),
                                                                   strips.count);
            if (!Draw(*paint.result, paint.mip_chain[0].get(),
                      backdrop ? material : decoration_material, paint.width, paint.height,
                      &paint.last_region, paint.last_local_x, paint.last_local_y, &paint.last_style,
                      &paint, strip_span, want_rim ? &rim : nullptr)) {
                FailPaint(paint, result);
                return std::nullopt;
            }

            CommitPaintRingDamage(paint, strips);
            paint.had_rim = want_rim;
            paint.key = next_key;
            paint.generation = ++generated;
            counters.partial_regions += (strips.count > 1);
            ++counters.rendered_regions;
            counters.rendered_pixels +=
                strips.count > 0 ? strips.Area()
                                 : std::uint64_t(paint.width) * std::uint64_t(paint.height);
            result.scene_changed = true;
        }
    }
    return result;
}

} // namespace prism::wm
