// SPDX-License-Identifier: Apache-2.0
#version 450
layout(location=0) out vec4 lighting;
layout(location=1) out vec4 material;
layout(location=2) out vec4 flags;
#ifdef TEST_UNSUPPORTED
#define INDEX_TYPE vec2
#else
#define INDEX_TYPE vec4
#endif
layout(location=3) out INDEX_TYPE indices;
#ifdef TEST_C1
layout(set=0, binding=4) uniform Constants { vec4 color; } c1;
#endif
void main() {
#ifdef TEST_C1
    lighting = c1.color;
#else
    lighting = vec4(1.0);
#endif
    material = vec4(2.0);
    flags = vec4(3.0);
    indices = INDEX_TYPE(4.0);
}
