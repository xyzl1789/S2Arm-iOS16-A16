// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
#version 450
layout(set=0,binding=0) uniform texture2D first;
layout(set=1,binding=0) uniform texture2D second;
layout(set=2,binding=0) uniform texture2D stable;
layout(set=3,binding=0) uniform sampler sampleNearest;
layout(location=0) out vec4 color;

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    // Premultiplied source red plus destination red, as in a shader blend.
    color = vec4(0.25 + texelFetch(sampler2D(first, sampleNearest), p, 0).r,
                 texelFetch(sampler2D(second, sampleNearest), p, 0).r,
                 texelFetch(sampler2D(stable, sampleNearest), p, 0).r, 1.0);
}
