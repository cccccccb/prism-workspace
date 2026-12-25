#version 100
precision mediump float;

varying vec2 uv;
uniform sampler2D image;
uniform vec2 halfpixel;
uniform float offset;

void main() {
    vec2 d = halfpixel * offset;
    vec4 sum = texture2D(image, uv + vec2(-d.x * 2.0, 0.0));
    sum += texture2D(image, uv + vec2(-d.x, d.y)) * 2.0;
    sum += texture2D(image, uv + vec2(0.0, d.y * 2.0));
    sum += texture2D(image, uv + vec2(d.x, d.y)) * 2.0;
    sum += texture2D(image, uv + vec2(d.x * 2.0, 0.0));
    sum += texture2D(image, uv + vec2(d.x, -d.y)) * 2.0;
    sum += texture2D(image, uv + vec2(0.0, -d.y * 2.0));
    sum += texture2D(image, uv + vec2(-d.x, -d.y)) * 2.0;
    gl_FragColor = sum / 12.0;
}
