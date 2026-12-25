#version 100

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
}
