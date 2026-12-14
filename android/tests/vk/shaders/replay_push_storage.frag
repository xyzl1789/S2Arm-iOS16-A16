// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
#version 450
layout(location=0) in vec4 vColor;
// 地址与大小在 NVN2 推常量槽里的存储缓冲（回放 NVN_RB_SBUFQ）：读第 0 个 uvec4
layout(set=1,binding=0,std430) readonly buffer S { uvec4 v[]; } sb;
layout(location=0) out vec4 color;
void main(){color=vec4(sb.v[0])/255.0;}
