#version 100
precision mediump float;

varying vec2 uv;
uniform sampler2D image;
uniform vec2 halfpixel;
uniform float offset;

void main() {
    vec2 d = halfpixel * offset;
    vec4 sum = texture2D(image, uv) * 4.0;
    sum += texture2D(image, uv - d);
    sum += texture2D(image, uv + d);
    sum += texture2D(image, uv + vec2(d.x, -d.y));
    sum += texture2D(image, uv - vec2(d.x, -d.y));
    gl_FragColor = sum * 0.125;
}
