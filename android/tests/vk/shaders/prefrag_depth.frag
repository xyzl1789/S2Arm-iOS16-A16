// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
#version 450
layout(location=0) out vec4 color;
#ifdef WRITE_RAMP
void main() {
    gl_FragDepth = (floor(gl_FragCoord.x) + 1.0) / 8.0;
    color = vec4(0.0);
}
#else
#ifdef SAMPLE_IN_FS
layout(set=0, binding=0) uniform texture2D depthImage;
layout(set=0, binding=1) uniform sampler depthSampler;
#else
layout(location=0) flat in float observed;
#endif
void main() {
#ifdef SAMPLE_IN_FS
    float observed = texelFetch(sampler2D(depthImage, depthSampler), ivec2(2, 1), 0).r;
#endif
    color = vec4(observed, 0, 0, 1);
}
#endif
