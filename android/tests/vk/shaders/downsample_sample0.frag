// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
#version 450
void main() {
    gl_SampleMask[0] = 1;
    int q = int(gl_FragCoord.x >= 2.0) + 2 * int(gl_FragCoord.y >= 2.0);
    gl_FragDepth = 0.125 + 0.25 * float(q);
}
