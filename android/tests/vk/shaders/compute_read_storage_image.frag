// SPDX-License-Identifier: Apache-2.0
#version 450
layout(set=0,binding=0,rgba8) readonly uniform image2D data;
layout(location=0) out vec4 color;
void main(){color=imageLoad(data,ivec2(0));}
