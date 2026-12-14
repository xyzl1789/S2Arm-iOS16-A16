// SPDX-License-Identifier: Apache-2.0
#version 450
#extension GL_EXT_samplerless_texture_functions : require
#ifndef POOL_SIZE
#define POOL_SIZE 2
#endif
layout(set=0,binding=0) uniform texture2D images[POOL_SIZE];
layout(location=0) out vec4 color;
void main(){color=texelFetch(images[0],ivec2(0),0);}
