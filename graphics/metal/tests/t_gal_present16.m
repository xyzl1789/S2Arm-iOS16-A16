// SPDX-License-Identifier: Apache-2.0
// 对照 cap_fs、pr_fs 的整数定格、翻转、边界钳位和最近邻放大。参数为 GAL 的出图库文件。
#import "../gal_present16.h"
#include <stdio.h>
#include <unistd.h>

#define CHECK(...) do { if (!(__VA_ARGS__)) { fprintf(stderr, "第 %d 行失败：%s\n", __LINE__, #__VA_ARGS__); return 1; } } while (0)

int main(int argc, char **argv) {
    alarm(20);
    @autoreleasepool {
        CHECK(argc == 2);
        id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
        id<MTLCommandQueue> queue = [dev newCommandQueue];
        NSError *error = nil;
        id<MTLLibrary> lib = [dev newLibraryWithURL:[NSURL fileURLWithPath:@(argv[1])] error:&error];
        S2AGalPresent16 states = {0};
        CHECK(lib && queue && s2a_gal16_prepare(&states, lib, &error));
        // BGRA，输入 alpha 为零。原图每行从左到右编号 1 至 4、5 至 8、9 至 12。
        uint8_t source[12][4];
        for (int i = 0; i < 12; ++i) {
            source[i][0] = i + 1; source[i][1] = 80 + i; source[i][2] = 200 - i; source[i][3] = 0;
        }
        id<MTLTexture> input = s2a_gal16_frame(dev, 4, 3);
        id<MTLTexture> frame = s2a_gal16_frame(dev, 3, 2);
        id<MTLTexture> output = s2a_gal16_frame(dev, 6, 4);
        CHECK(input && frame && output);
        [input replaceRegion:MTLRegionMake2D(0, 0, 4, 3) mipmapLevel:0 withBytes:source bytesPerRow:16];
        const struct { int x, y; BOOL flipX, flipY; int expected[6]; } cases[] = {
            {1, 1, NO, NO, {6,7,8,10,11,12}}, {1, 1, YES, NO, {8,7,6,12,11,10}},
            {1, 1, NO, YES, {10,11,12,6,7,8}}, {1, 1, YES, YES, {12,11,10,8,7,6}},
            {-1, -1, NO, NO, {1,1,2,1,1,2}}, {2, 2, NO, NO, {11,12,12,11,12,12}}
        };
        for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) @autoreleasepool {
            id<MTLCommandBuffer> cb = [queue commandBufferWithUnretainedReferences];
            CHECK(cb && !s2a_gal16_encode(cb, &states, input, input, output, 0, 0, NO, NO));
            CHECK(!s2a_gal16_encode(cb, &states, input, frame, frame, 0, 0, NO, NO));
            CHECK(!s2a_gal16_encode(cb, &states, input, frame, output, INT32_MAX, 0, NO, NO));
            CHECK(s2a_gal16_encode(cb, &states, input, frame, output, cases[i].x, cases[i].y, cases[i].flipX, cases[i].flipY));
            [cb commit];
            [cb waitUntilCompleted];
            CHECK(cb.status == MTLCommandBufferStatusCompleted);
            for (int scale = 1; scale <= 2; ++scale) {
                id<MTLTexture> t = scale == 1 ? frame : output;
                uint8_t pixels[24][4];
                [t getBytes:pixels bytesPerRow:t.width * 4 fromRegion:MTLRegionMake2D(0,0,t.width,t.height) mipmapLevel:0];
                for (NSUInteger y = 0; y < t.height; ++y) for (NSUInteger x = 0; x < t.width; ++x) {
                    int index = cases[i].expected[(y / scale) * 3 + x / scale] - 1;
                    uint8_t *pixel = pixels[y * t.width + x];
                    CHECK(!memcmp(pixel, source[index], 3) && pixel[3] == 255);
                }
            }
        }
        // 用共享事件保证 GPU 暂时无法消费。调用者先释放所有纹理引用，未编码的对照应先消失。
        __weak id<MTLTexture> weakSource, weakFrame, weakTarget, weakControl;
        @autoreleasepool {
            id<MTLSharedEvent> gate = [dev newSharedEvent];
            id<MTLCommandBuffer> cb = [queue commandBufferWithUnretainedReferences];
            CHECK(cb && gate);
            [cb encodeWaitForEvent:gate value:1];
            @autoreleasepool {
                id<MTLTexture> src = s2a_gal16_frame(dev, 4, 3), tmp = s2a_gal16_frame(dev, 3, 2);
                id<MTLTexture> dst = s2a_gal16_frame(dev, 6, 4), control = s2a_gal16_frame(dev, 6, 4);
                CHECK(src && tmp && dst && control);
                [src replaceRegion:MTLRegionMake2D(0, 0, 4, 3) mipmapLevel:0 withBytes:source bytesPerRow:16];
                weakSource = src; weakFrame = tmp; weakTarget = dst; weakControl = control;
                CHECK(s2a_gal16_encode(cb, &states, src, tmp, dst, 1, 1, NO, NO));
            }
            @autoreleasepool { CHECK(!weakControl && weakSource && weakFrame && weakTarget); }
            [cb commit];
            BOOL alive;
            @autoreleasepool { alive = weakSource && weakFrame && weakTarget; }
            gate.signaledValue = 1;
            [cb waitUntilCompleted];
            CHECK(alive && cb.status == MTLCommandBufferStatusCompleted);
        }
        for (int i = 0; i < 100; ++i) {
            @autoreleasepool { if (!weakSource && !weakFrame && !weakTarget) break; }
            usleep(1000);
        }
        CHECK(!weakSource && !weakFrame && !weakTarget);
        printf("%s，6 组定格与采样，36 个定格像素、144 个放大像素及透明度全部正确，纹理在途存活且完成后释放\n", dev.name.UTF8String);
    }
    return 0;
}
