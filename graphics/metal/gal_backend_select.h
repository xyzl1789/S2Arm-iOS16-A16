// SPDX-License-Identifier: Apache-2.0
#pragma once

enum { GAL_BE_NONE = 0, GAL_BE_MTL4 = 1, GAL_BE_MTL3 = 2 };

#ifdef __OBJC__
#import <Metal/Metal.h>
#include <stdlib.h>
#include <string.h>

// 必须在 GAL_MTL4_ZONE_BEGIN 之外定义，避免旧系统上的版本判断被折叠。
static inline int gal_be_select(int *compat, int *legacy) {
    *compat = *legacy = 0;
    if (@available(macOS 26.0, iOS 26.0, *)) {
        const char *value = getenv("NXGAL_BE");
        return value && !strcmp(value, "mtl3") ? GAL_BE_MTL3 : GAL_BE_MTL4;
    }
    if (@available(macOS 15.0, iOS 18.0, *)) {
        *compat = 1;
        return GAL_BE_MTL3;
    }
#if TARGET_OS_IOS && !TARGET_OS_MACCATALYST
    if (@available(iOS 16.3, *)) {
        *compat = *legacy = 1;
        return GAL_BE_MTL3;
    }
#endif
    return GAL_BE_NONE;
}

// iOS 16 没有 setVertexBuffer:offset:attributeStride:atIndex:，管线必须给定实际跨度。
static inline BOOL gal_fixed_vertex_stride(void) {
    if (@available(macOS 14.0, iOS 17.0, *)) return NO;
    return YES;
}

static inline BOOL gal_device_supports_bc(id<MTLDevice> device) {
    if (@available(macOS 11.0, iOS 16.4, *)) return device.supportsBCTextureCompression;
    return NO;
}
#endif
