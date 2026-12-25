#version 100
precision highp float;

varying vec2 uv;
uniform sampler2D image;
uniform vec2 size;
uniform sampler2D contour_mask;
uniform float contour_enabled;
uniform vec2 image_uv_scale;
uniform vec4 box;
uniform float radius;
uniform float shadow;
uniform float blur_enabled;
uniform float border_width;
uniform vec4 border_color;
uniform vec4 shadow_color;
uniform float shadow_offset;
uniform float rim_intensity;
uniform float rim_phase;
uniform vec3 rim_c0;
uniform vec3 rim_c1;
uniform vec3 rim_c2;
uniform vec3 rim_c3;

float distance_box(vec2 p) {
    vec2 q = abs(p - (box.xy + box.zw * 0.5)) - (box.zw * 0.5 - vec2(radius));
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
}

vec3 prism_spectrum(float t) {
    float s = fract(t) * 4.0;
    if (s < 1.0) {
        return mix(rim_c0, rim_c1, smoothstep(0.0, 1.0, s));
    }
    if (s < 2.0) {
        return mix(rim_c1, rim_c2, smoothstep(0.0, 1.0, s - 1.0));
    }
    if (s < 3.0) {
        return mix(rim_c2, rim_c3, smoothstep(0.0, 1.0, s - 2.0));
    }
    return mix(rim_c3, rim_c0, smoothstep(0.0, 1.0, s - 3.0));
}

void main() {
    vec2 logical_uv = uv;
    vec2 p = logical_uv * size;
    float d = distance_box(p);
    float inside = contour_enabled > 0.5
        ? texture2D(contour_mask, logical_uv).a
        : 1.0 - smoothstep(-0.5, 0.5, d);
    vec2 image_uv = uv * image_uv_scale;
    vec4 c = vec4(0.0);
#ifdef PRISM_BACKDROP
    c = texture2D(image, image_uv) * inside;
#endif
    if (contour_enabled > 0.5) {
        gl_FragColor = c;
        return;
    }

    float sd = max(distance_box(p - vec2(0.0, shadow_offset)), 0.0);
    float a = shadow > 0.0
        ? exp(-sd * sd / (shadow * shadow * 0.32)) * shadow_color.a * (1.0 - inside)
        : 0.0;
    c += vec4(shadow_color.rgb * a, a) * (1.0 - c.a);

    float ring = (1.0 - smoothstep(border_width - 0.5, border_width + 0.5, abs(d))) * (1.0 - inside);
    vec4 b = vec4(border_color.rgb * border_color.a, border_color.a) * ring;
    c = b + c * (1.0 - b.a);

    if (rim_intensity > 0.001) {
        vec2 rel = p - (box.xy + box.zw * 0.5);
        float ang = atan(rel.y, rel.x) / 6.2831853 + 0.5;
        vec3 rim_rgb = prism_spectrum(ang - rim_phase * 0.15915494);
        float rim_w = max(border_width, 1.8);
        float rim_ring = (1.0 - smoothstep(rim_w - 0.45, rim_w + 0.65, abs(d))) * (1.0 - inside);
        float rim_halo = exp(-max(d, 0.0) * max(d, 0.0) / 16.0) * 0.28 * (1.0 - inside);
        float rim_a = clamp((rim_ring + rim_halo) * rim_intensity, 0.0, 1.0);
        vec4 rb = vec4(rim_rgb * rim_a, rim_a);
        c = rb + c * (1.0 - rb.a);
    }

    gl_FragColor = c;
}
