// SPDX-License-Identifier: Apache-2.0
#pragma once
#import <Metal/Metal.h>

// 仅适用于可以从源码重新编译的着色器。不能改变离线库的最低系统或改写纹理原子语义。
static inline void s2a_msl_math(MTLCompileOptions *o) {
#if (defined(__IPHONE_18_0) || defined(__MAC_15_0) || defined(__TVOS_18_0))
    if (@available(iOS 18.0, macOS 15.0, tvOS 18.0, *)) {
        o.mathMode = MTLMathModeRelaxed;
        return;
    }
#endif
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    o.fastMathEnabled = NO; // 老系统上保留 NaN 和 Inf
#pragma clang diagnostic pop
}

// 出包仍固定 3.2，NVN 在新系统继续用系统默认版本。
static inline MTLCompileOptions *s2a_msl_options(BOOL forPack) {
    MTLCompileOptions *o = [MTLCompileOptions new];
    o.preserveInvariance = YES;
    s2a_msl_math(o);
#if (defined(__IPHONE_18_0) || defined(__MAC_15_0) || defined(__TVOS_18_0))
    if (@available(iOS 18.0, macOS 15.0, tvOS 18.0, *)) {
        if (forPack) o.languageVersion = MTLLanguageVersion3_2;
        return o;
    }
#else
    (void)forPack;
#endif
    if (@available(iOS 17.0, macOS 14.0, tvOS 17.0, *)) o.languageVersion = MTLLanguageVersion3_1;
    else if (@available(iOS 16.0, macOS 13.0, tvOS 16.0, *)) o.languageVersion = MTLLanguageVersion3_0;
    return o;
}
