// Dock 图标（macos/dock_icon.h，#2675）离屏单测：不开窗口，只画位图读像素。
//   期望按 macOS 图标网格手算：1024 画布，内容区 824 居中（边距 100），圆角半径 824×0.225≈185。
//   ① 空输入 → nil；② 出图 1024×1024；③ 画布四角透明；④ 内容区四角在圆角外、不是封面色；
//   ⑤ 中心与四条边中点是封面色且不透明；⑥ 横图取中央方形（两侧蓝条不进图标）。
#import <AppKit/AppKit.h>
#include "../dock_icon.h"

static int fails;
#define CHECK(c, what) do { if (c) printf("✓ %s\n", what); else { printf("✗ %s\n", what); fails++; } } while (0)

// w×h 的源图：中间是红色，左右各 bar 列是蓝色（bar = 0 即全红）
static CGImageRef source(size_t w, size_t h, size_t bar) {
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef c = CGBitmapContextCreate(NULL, w, h, 8, 0, cs, (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(cs);
    CGContextSetRGBFillColor(c, 1, 0, 0, 1); CGContextFillRect(c, CGRectMake(0, 0, w, h));
    CGContextSetRGBFillColor(c, 0, 0, 1, 1);
    CGContextFillRect(c, CGRectMake(0, 0, bar, h)); CGContextFillRect(c, CGRectMake(w - bar, 0, bar, h));
    CGImageRef img = CGBitmapContextCreateImage(c);
    CGContextRelease(c);
    return img;
}

typedef struct { uint8_t *px; size_t w, h, row; } Bits;
static Bits pixels(NSImage *icon) {
    CGImageRef img = [icon CGImageForProposedRect:NULL context:nil hints:nil];
    Bits b = { NULL, CGImageGetWidth(img), CGImageGetHeight(img), 0 };
    b.row = b.w * 4; b.px = calloc(b.row * b.h, 1);
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef c = CGBitmapContextCreate(b.px, b.w, b.h, 8, b.row, cs, (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(cs);
    CGContextDrawImage(c, CGRectMake(0, 0, b.w, b.h), img);
    CGContextRelease(c);
    return b;
}
static const uint8_t *at(Bits b, size_t x, size_t y) { return b.px + y * b.row + x * 4; }
static int red(const uint8_t *p) { return p[0] > 220 && p[1] < 30 && p[2] < 30 && p[3] == 255; }
static int blue(const uint8_t *p) { return p[2] > 120 && p[0] < 60; }

int main(void) {
    @autoreleasepool {
        CHECK(s2a_mac_dock_icon(NULL) == nil, "① 空输入 → nil（宿主保持包内默认图标）");

        CGImageRef sq = source(256, 256, 0);
        NSImage *icon = s2a_mac_dock_icon(sq);
        CGImageRelease(sq);
        Bits b = pixels(icon);
        CHECK(b.w == 1024 && b.h == 1024, "② 出图 1024×1024");
        CHECK(at(b, 2, 2)[3] == 0 && at(b, 1021, 2)[3] == 0 && at(b, 2, 1021)[3] == 0 && at(b, 1021, 1021)[3] == 0, "③ 画布四角透明");
        // 内容区角点 (102,102) 离圆角圆心 (285,285) 约 259 > 半径 185：在圆角外，不能是封面红（最多只有阴影）
        CHECK(!red(at(b, 102, 102)) && !red(at(b, 921, 102)) && !red(at(b, 102, 921)) && !red(at(b, 921, 921)), "④ 内容区四角在圆角外、不是封面色（直角满幅即红）");
        CHECK(red(at(b, 512, 512)), "⑤a 中心是封面色、不透明");
        CHECK(red(at(b, 104, 512)) && red(at(b, 919, 512)) && red(at(b, 512, 104)) && red(at(b, 512, 919)), "⑤b 四条边中点在内容区内、是封面色");
        CHECK(at(b, 60, 512)[0] < 30, "⑤c 内容区外的留白里没有封面色");
        free(b.px);

        CGImageRef wide = source(300, 200, 50);   // 横图：中间 200 列红、左右各 50 列蓝 → 取中央方形应全红
        Bits wb = pixels(s2a_mac_dock_icon(wide));
        CGImageRelease(wide);
        CHECK(red(at(wb, 104, 512)) && red(at(wb, 919, 512)) && !blue(at(wb, 104, 512)) && !blue(at(wb, 919, 512)), "⑥ 横图取中央方形（两侧蓝条不进图标）");
        free(wb.px);
    }
    if (fails) { printf("✗ t_dock_icon：%d 项不通\n", fails); return 1; }
    printf("✓ t_dock_icon：全过\n");
    return 0;
}
