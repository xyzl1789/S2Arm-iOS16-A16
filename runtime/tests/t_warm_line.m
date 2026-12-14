// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// 齿轮菜单的后台预热行（ios/warm_line.m，#502）：文案取真的 zh-Hans 表（mk 把 zh-Hans.lproj 拷在可执行文件旁），期望按定好的格式手算——
//   「后台预热 35k/40k，约 N 秒」，首遇在编不为 0 时接「 + 首遇 n」；全部编完且首遇为 0 → 不出这一行（nil）
#import <Foundation/Foundation.h>
#import "../../ios/warm_line.h"
#include <math.h>
#include <stdio.h>

static int fails;
#define CK(c, ...) do { if (c) printf("通 "); else { printf("红 "); fails++; } printf(__VA_ARGS__); printf("\n"); } while (0)
#define EQ(got, want, what) do { NSString *g_ = (got); CK([g_ ?: @"(nil)" isEqual:(want)], "%s：%s", what, (g_ ?: @"(nil)").UTF8String); } while (0)

int main(void) {
    @autoreleasepool {
        // 后台继续（phase 2）：40000 行编了 35000，每秒 500 行 → 剩 5000 行 = 10 秒
        EQ(s2a_warm_menu_line(2, 40000, 35000, 500, 0), @"后台预热 35k/40k，约 10 秒", "预热中：数量 + 剩余秒数");
        EQ(s2a_warm_menu_line(2, 40000, 35000, 500, 12), @"后台预热 35k/40k，约 10 秒 + 首遇 12", "首遇在编不为 0：后面接首遇");
        EQ(s2a_warm_menu_line(1, 40000, 35000, 500, 0), @"后台预热 35k/40k，约 10 秒", "加载页阶段同样算");
        EQ(s2a_warm_menu_line(2, 40000, 35000, 0, 0), @"后台预热 35k/40k", "速率没测出来：不写剩余时间");
        EQ(s2a_warm_menu_line(2, 40000, 35000, NAN, 0), @"后台预热 35k/40k", "速率不是数：不写剩余时间");
        // 剩余时间：< 120 秒写秒，否则按分钟往上取
        EQ(s2a_warm_menu_line(2, 40000, 4000, 100, 0), @"后台预热 4k/40k，约 6 分钟", "剩 360 秒 = 6 分钟");
        EQ(s2a_warm_menu_line(2, 1119, 1000, 1, 0), @"后台预热 1k/1.2k，约 119 秒", "剩 119 秒仍写秒");
        EQ(s2a_warm_menu_line(2, 1120, 1000, 1, 0), @"后台预热 1k/1.2k，约 2 分钟", "剩 120 秒改写分钟");
        EQ(s2a_warm_menu_line(2, 1121, 1000, 1, 0), @"后台预热 1k/1.2k，约 3 分钟", "剩 121 秒进到 3 分钟");
        EQ(s2a_warm_menu_line(2, 500, 499, 1000, 0), @"后台预热 499/500，约 1 秒", "不足 1 秒写 1 秒");
        EQ(s2a_warm_menu_line(2, 40000, 39950, 50, 0), @"后台预热 39k/40k，约 1 秒", "快编完：已完成往下取，不显示成 40k/40k");
        // 消失：清单编完且首遇为 0
        CK(s2a_warm_menu_line(3, 40000, 40000, 0, 0) == nil, "全部完成、首遇 0：这一行消失");
        CK(s2a_warm_menu_line(2, 40000, 40000, 500, 0) == nil, "后台阶段但已编完、首遇 0：消失");
        CK(s2a_warm_menu_line(0, 0, 0, 0, 0) == nil, "没有清单、首遇 0：不出");
        // 清单完了首遇还在编：只写首遇
        EQ(s2a_warm_menu_line(3, 40000, 40000, 0, 5), @"后台预热 + 首遇 5", "清单完、首遇还在编：照样显示");
        EQ(s2a_warm_menu_line(0, 0, 0, 0, 3), @"后台预热 + 首遇 3", "没有清单、只有首遇：照样显示");
        // 行数短写
        EQ(s2a_warm_count(999, NO), @"999", "999 原样");
        EQ(s2a_warm_count(1540, NO), @"1.5k", "1540 往下取 1.5k");
        EQ(s2a_warm_count(1540, YES), @"1.6k", "1540 往上取 1.6k");
        EQ(s2a_warm_count(2000, YES), @"2k", "整千不带小数");
        EQ(s2a_warm_count(9990, YES), @"10k", "9990 往上取到 10k");
        EQ(s2a_warm_count(40001, YES), @"41k", "40001 往上取 41k");
        EQ(s2a_warm_count(-5, NO), @"0", "负数按 0");
    }
    if (fails) printf("✗ t_warm_line：%d 项不通\n", fails); else printf("✓ t_warm_line：全过\n");
    return fails ? 1 : 0;
}
