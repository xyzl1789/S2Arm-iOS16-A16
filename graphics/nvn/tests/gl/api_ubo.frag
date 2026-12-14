#version 320 es
precision highp float;
layout(std140) uniform Tint { vec4 uTint; float uGain; };
uniform float uBias;
out vec4 oColor;
void main() { oColor = uTint * uGain + vec4(uBias); }
