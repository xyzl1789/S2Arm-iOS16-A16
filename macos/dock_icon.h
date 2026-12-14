// Mac 游戏运行时的 Dock / Cmd+Tab 图标（#994 换成封面，#2675 套 macOS 图标规范）。
//   macOS 只给应用包里的 .icns 套圆角蒙版，运行时设的 applicationIconImage 原样显示：封面原图在 Dock 里是直角满幅、跟系统图标不齐。
//   这里按 macOS 图标网格把封面画成成品图标：1024 画布、居中 824 内容区、圆角（约 22.5%）、透明边角、淡阴影。
//   横图 / 竖图先取中央方形（同游戏库卡片裁法）。只放头文件（static inline），宿主 front_mac.m 和单测各自 include，不进任何链接清单。
#pragma once
#import <AppKit/AppKit.h>

enum { S2A_DOCK_ICON_CANVAS = 1024, S2A_DOCK_ICON_CONTENT = 824 };

// 封面 → Dock 图标；raw 为空或画不出来返回 nil（调用方保持宿主包默认图标）。不接管 raw 的所有权。
static inline NSImage *s2a_mac_dock_icon(CGImageRef raw) {
    if (!raw) return nil;
    size_t w = CGImageGetWidth(raw), h = CGImageGetHeight(raw), side = MIN(w, h);
    if (!side) return nil;
    CGImageRef square = w == h ? CGImageRetain(raw) : CGImageCreateWithImageInRect(raw, CGRectMake((w - side) / 2, (h - side) / 2, side, side));
    if (!square) return nil;
    const CGFloat canvas = S2A_DOCK_ICON_CANVAS, content = S2A_DOCK_ICON_CONTENT, inset = (canvas - content) / 2, radius = content * 0.225;
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef ctx = CGBitmapContextCreate(NULL, S2A_DOCK_ICON_CANVAS, S2A_DOCK_ICON_CANVAS, 8, 0, cs, (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(cs);
    if (!ctx) { CGImageRelease(square); return nil; }
    CGRect box = CGRectMake(inset, inset, content, content);
    CGPathRef shape = CGPathCreateWithRoundedRect(box, radius, radius, NULL);
    // 淡阴影：先用同一形状画一层带阴影的白底（被封面盖住，只露出外圈阴影；封面带透明时透出白底、不是黑块），再裁成圆角画封面
    CGContextSaveGState(ctx);
    CGColorRef shadow = CGColorCreateSRGB(0, 0, 0, 0.30);
    CGContextSetShadowWithColor(ctx, CGSizeMake(0, -10), 24, shadow);
    CGColorRelease(shadow);
    CGContextAddPath(ctx, shape);
    CGContextSetRGBFillColor(ctx, 1, 1, 1, 1);
    CGContextFillPath(ctx);
    CGContextRestoreGState(ctx);
    CGContextAddPath(ctx, shape);
    CGContextClip(ctx);
    CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);   // Switch 自带图标多是 256：放大到 824 用高质量插值
    CGContextDrawImage(ctx, box, square);
    CGPathRelease(shape);
    CGImageRelease(square);
    CGImageRef out = CGBitmapContextCreateImage(ctx);
    CGContextRelease(ctx);
    if (!out) return nil;
    NSImage *icon = [[NSImage alloc] initWithCGImage:out size:NSMakeSize(canvas, canvas)];
    CGImageRelease(out);
    return icon;
}
