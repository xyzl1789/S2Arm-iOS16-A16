// SPDX-License-Identifier: Apache-2.0
#pragma once
#import <QuartzCore/CAMetalLayer.h>

// iOS 16 使用已有的经典出图线程。运行时改模式也必须经过同一判断。
static inline int s2a_present_link_mode(int requested) {
    if (@available(iOS 17.0, tvOS 17.0, macOS 14.0, *)) return requested;
    return 0;
}
static inline id<CAMetalDrawable> s2a_present_drawable(CAMetalLayer *layer, id<CAMetalDrawable> supplied) {
    return supplied ?: [layer nextDrawable];
}
