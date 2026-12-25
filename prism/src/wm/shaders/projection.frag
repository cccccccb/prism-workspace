#version 100
precision mediump float;

uniform sampler2D image;
uniform float opacity;
varying vec2 uv;

void main() {
    gl_FragColor = texture2D(image, uv) * opacity;
}
