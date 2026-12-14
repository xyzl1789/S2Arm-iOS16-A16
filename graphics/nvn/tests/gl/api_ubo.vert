#version 320 es
layout(std140) uniform Xform { mat4 uMvp; float uW[4]; vec3 uC; } xf;
in vec2 aPos;
void main() { gl_Position = xf.uMvp * vec4(aPos, 0.0, 1.0) * xf.uW[1] + vec4(xf.uC, 0.0); }
