// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
#version 450
layout(set = 0, binding = 0, std430) writeonly buffer DrawArgs {
    uvec4 args;
};
void main() {
    args = uvec4(3, 1, 0, 0);
}
