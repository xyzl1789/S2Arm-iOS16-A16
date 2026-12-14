// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
#version 450
layout(set = 0, binding = 0, std430) readonly buffer DrawArgs {
    uvec4 args;
};
layout(location = 0) out vec4 color;
void main() {
    color = args == uvec4(3, 1, 0, 0) ? vec4(0, 1, 0, 1) : vec4(1, 0, 0, 1);
}
