// SPDX-License-Identifier: Apache-2.0
// 与 Probe.m 一起链接，程序旁放宿主的 Probe.metallib。真实画布不挂窗口，不能据此判定屏幕颜色。
#import <UIKit/UIKit.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <stdio.h>
#include <unistd.h>

#ifdef S2A_READONLY_HOST16
#include "../../../graphics/metal/gal_abi.h"
extern uint64_t nxgal_helper_compiles(void);
#endif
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
        dispatch_semaphore_t done = dispatch_semaphore_create(0);
        __block int status = 0;
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            for (unsigned i = 0; i < 2 && !status; ++i) @autoreleasepool {
                NSString *result = s2a_compat_probe(layer);
                fprintf(stderr, "%s\n", result.UTF8String);
                if (![result hasPrefix:@"计算读回 42"]) status = 2;
#ifdef S2A_READONLY_HOST16
                else if (![result containsString:@"双队列出图完成"]) status = 4;
                else if (![result containsString:@"GAL 定格像素校验通过"]) status = 3;
                else if (@available(iOS 18.0, *)) { /* 保留原宿主检查 */ }
                else if (![result containsString:@"完整 GAL 离屏 3072/3072"]) status = 5;
                else if (getenv("NXGAL_M3_RUNTIME") || nxgal_init(0) != -2) status = 6;
                else if (nxgal_helper_compiles()) status = 7;
#endif
            }
            dispatch_semaphore_signal(done);
        });
        while (dispatch_semaphore_wait(done, DISPATCH_TIME_NOW))
            [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
        return status;
    }
}
