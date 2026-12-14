// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
#version 450
layout(location=0) in vec4 vColor;
// NVN2 推常量槽：256 字节 = 16 个 vec4（nvn2_cmd.h NVN2_PUSH_BYTES）；读第 1 个 vec4（字节 16..31）
layout(set=0,binding=1,std140) uniform Push { uvec4 v[16]; } pc;
layout(location=0) out vec4 color;
void main(){color=vec4(pc.v[1])/255.0;}
