// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
#version 450
layout(rgba8, set=0, binding=0) uniform image2D targetImage;
layout(location=0) out vec4 color;
void main() {
    color = vec4(1);
    if (ivec2(gl_FragCoord.xy) == ivec2(0)) {
        vec4 old = imageLoad(targetImage, ivec2(0));
        imageStore(targetImage, ivec2(0), vec4(old.r, 1.0 - old.g, old.b, old.a));
        color = old;
    }
}
