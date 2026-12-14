// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
#version 450
layout(set=0, binding=0) uniform texture2D depthImage;
layout(set=0, binding=1) uniform sampler depthSampler;
layout(location=0) flat out float observed;
void main() {
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
    observed = texelFetch(sampler2D(depthImage, depthSampler), ivec2(2, 1), 0).r;
}
