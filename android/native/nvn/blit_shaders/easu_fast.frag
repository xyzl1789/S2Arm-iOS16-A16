// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
//
// Adreno 750 (Snapdragon 8 Gen 3) FP16-optimized 5-tap Catmull-Rom bicubic + [min, max] anti-ringing
// + zero-extra-tap inline scalar-luma CAS micro-sharpen, with compile-time transform specialization.
#version 450
precision mediump float;
precision highp int;

layout(set = 0, binding = 0) uniform sampler2D uSrc;
layout(location = 0) out mediump vec4 fragColor;

layout(constant_id = 0) const uint k_swap_rb = 2u;
layout(constant_id = 1) const uint k_encode_srgb = 2u;
layout(constant_id = 2) const uint k_full_cover = 0u;
// 0 = dynamic pc.transform; 1 = IDENTITY; 2 = ROT90; 4 = ROT180; 8 = ROT270
layout(constant_id = 3) const uint k_transform = 0u;

layout(push_constant) uniform Push {
    highp vec4 con0;
    highp vec4 con1;
    highp vec4 con2;
    highp vec4 con3;
    highp vec2 dstOrigin;
    highp vec2 dstSize;
    uint swapRb;
    uint encodeSrgb;
    highp vec2 uprightSize;
    uint transform;
    uint _pad;
} pc;

// Fast 8-bit-exact (<0.35/255 max error) FP16 sRGB transfer using sqrt instead of 3x pow()
mediump vec3 srgbEncodeFast(mediump vec3 c) {
    c = clamp(c, vec3(0.0), vec3(1.0));
    mediump vec3 s1 = sqrt(c);
    mediump vec3 s2 = sqrt(s1);
    mediump vec3 s3 = sqrt(s2);
    mediump vec3 hi = 0.662002687 * s1 + 0.684122060 * s2 - 0.323583601 * s3 - 0.0225411470 * c;
    return mix(c * 12.92, hi, greaterThan(c, vec3(0.0031308)));
}

void main() {
    highp vec2 frag = gl_FragCoord.xy;
    uint tr = (k_transform == 0u) ? pc.transform : k_transform;
    if (tr == 2u) frag = vec2(frag.y, pc.uprightSize.y - frag.x);
    else if (tr == 4u) frag = pc.uprightSize - frag;
    else if (tr == 8u) frag = vec2(pc.uprightSize.x - frag.y, frag.x);

    highp vec2 pos = (k_full_cover != 0u) ? floor(frag) : floor(frag - pc.dstOrigin);
    if (k_full_cover == 0u) {
        if (pos.x < 0.0 || pos.y < 0.0 || pos.x >= pc.dstSize.x || pos.y >= pc.dstSize.y) {
            fragColor = vec4(0.0, 0.0, 0.0, 1.0);
            return;
        }
    }

    highp vec2 tc = pos * pc.con0.xy + pc.con0.zw;
    highp vec2 tc0 = floor(tc);

    // Pure FP16 fractional Catmull-Rom weights (2x dual-issue ALU + Wave128 occupancy on Adreno 750)
    mediump vec2 f = tc - tc0;
    mediump vec2 f2 = f * f;
    mediump vec2 f3 = f2 * f;

    mediump vec2 w0 = f2 - 0.5 * (f3 + f);
    mediump vec2 w1 = 1.5 * f3 - 2.5 * f2 + 1.0;
    mediump vec2 w3 = 0.5 * (f3 - f2);
    mediump vec2 w2 = 1.0 - w0 - w1 - w3;

    mediump vec2 w12 = w1 + w2;
    mediump vec2 off12 = w2 / w12;
    highp vec2 off12h = off12;

    highp vec2 invSize = pc.con1.xy;
    highp vec2 uv0  = (tc0 - 0.5) * invSize;
    highp vec2 uv3  = (tc0 + 2.5) * invSize;
    highp vec2 uv12 = (tc0 + 0.5 + off12h) * invSize;

    // 5 hardware-bilinear RGBA fetches (stays in graphics pass -> full Adreno 750 UBWC 4.0)
    mediump vec3 cN = texture(uSrc, vec2(uv12.x, uv0.y)).rgb;
    mediump vec3 cW = texture(uSrc, vec2(uv0.x,  uv12.y)).rgb;
    mediump vec3 cC = texture(uSrc, vec2(uv12.x, uv12.y)).rgb;
    mediump vec3 cE = texture(uSrc, vec2(uv3.x,  uv12.y)).rgb;
    mediump vec3 cS = texture(uSrc, vec2(uv12.x, uv3.y)).rgb;

    mediump float cwN = w12.x * w0.y;
    mediump float cwW = w0.x  * w12.y;
    mediump float cwC = w12.x * w12.y;
    mediump float cwE = w3.x  * w12.y;
    mediump float cwS = w12.x * w3.y;
    mediump float invW = 1.0 / (cwN + cwW + cwC + cwE + cwS);

    mediump vec3 col = (cN * cwN + cW * cwW + cC * cwC + cE * cwE + cS * cwS) * invW;

    // Neighborhood [min, max] anti-ringing envelope
    mediump vec3 cMin = min(cC, min(min(cN, cS), min(cW, cE)));
    mediump vec3 cMax = max(cC, max(max(cN, cS), max(cW, cE)));
    col = clamp(col, cMin, cMax);

    // Scalar-luma inline CAS micro-sharpen (1x sqrt instead of 3x sqrt -> -67% SFU ops on Adreno 750)
    mediump vec3 avg4 = 0.25 * (cN + cS + cW + cE);
    mediump float lMin = dot(cMin, vec3(0.25, 0.5, 0.25));
    mediump float lMax = dot(cMax, vec3(0.25, 0.5, 0.25));
    mediump float amp = sqrt(clamp(min(lMin, 1.0 - lMax) / max(lMax, 1e-4), 0.0, 1.0));
    col = clamp(col + (col - avg4) * (0.20 * amp), cMin, cMax);

    bool doEncode = (k_encode_srgb == 2u) ? (pc.encodeSrgb != 0u) : (k_encode_srgb != 0u);
    if (doEncode) col = srgbEncodeFast(col);
    bool doSwap = (k_swap_rb == 2u) ? (pc.swapRb != 0u) : (k_swap_rb != 0u);
    if (doSwap) col = col.bgr;
    fragColor = vec4(col, 1.0);
}
