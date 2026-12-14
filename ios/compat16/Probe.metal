// SPDX-License-Identifier: Apache-2.0
#include <metal_stdlib>
using namespace metal;
struct Args { device const uint *src; device uint *dst; };
kernel void inc(device const Args &a [[buffer(0)]]) { *a.dst = *a.src + 1u; }
vertex float4 vert(uint i [[vertex_id]]) {
    float2 p[] = {float2(-1,-1), float2(3,-1), float2(-1,3)};
    return float4(p[i],0,1);
}
fragment float4 frag(device const Args &a [[buffer(0)]]) {
    return *a.dst == 42u ? float4(0,0.65,0.4,1) : float4(1,0,0,1);
}
