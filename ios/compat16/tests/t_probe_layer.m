// SPDX-License-Identifier: Apache-2.0
// 与 Probe.m 一起链接，程序旁放宿主的 Probe.metallib。真实画布不挂窗口，不能据此判定屏幕颜色。
#import <UIKit/UIKit.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <stdio.h>
#include <unistd.h>

extern NSString *s2a_compat_probe(CAMetalLayer *layer);

int main(void) {
    alarm(20);
    @autoreleasepool {
        CAMetalLayer *layer = [CAMetalLayer layer];
        layer.device = MTLCreateSystemDefaultDevice();
        layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
        layer.frame = CGRectMake(0, 0, 96, 28);
        layer.drawableSize = CGSizeMake(96, 28);
        if (!layer.device) return 1;
        for (unsigned i = 0; i < 2; ++i) @autoreleasepool {
            NSString *result = s2a_compat_probe(layer);
            fprintf(stderr, "%s\n", result.UTF8String);
            if (![result hasPrefix:@"计算读回 42"]) return 2;
#ifdef S2A_READONLY_HOST16
            if (![result containsString:@"双队列出图完成"]) return 4;
            if (![result containsString:@"GAL 定格像素校验通过"]) return 3;
#endif
        }
    }
    return 0;
}
