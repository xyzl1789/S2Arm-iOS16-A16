// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// 乙布局起宿主前要围的别名区伸出段（vawin.c s2a_window_prefence_range）。
// 背景（D-6ZMK 等 15 局 11 台）：同进程后导入大款、起宿主前重占成乙（窗口放不下标准布局），窗口末到 2^39 原先到布局开远端时才围，
//   中间 GC 把区段放进去，开远端判重叠、不开远端，伸出窗口的映射回内存不足而崩。实机那局：窗口 0x7180000000 +29696 MB，本款要 70152 MB，上界 0x8000000000。
// 期望按规则手写：① 实机那局 → 要围 [0x78c0000000, 0x8000000000)  ② 甲（窗口 34850 MB ≥ 要 32802 MB）→ 不围（窗口之上是宿主高位区）
//   ③ 乙但窗口已顶到上界（构造期按需）→ 不围  ④ 36 位款在 2^36 以上的块 → 不围  ⑤ 没占到窗口（res 0）→ 不围
#include "../src/native.h"
#include <stdio.h>
#include <stdlib.h>
__attribute__((constructor(100))) static void noreserve(void) { setenv("S2A_VAWIN_NORESERVE", "1", 1); }   // 先于 vawin.c 的构造函数（101）：不占窗口
static int bad;
#define CHECK(c, ...) do { if (c) { printf("✓ "); } else { printf("✗ "); bad++; } printf(__VA_ARGS__); putchar('\n'); } while (0)
#define MB (1ull << 20)
int main(void) {
    uint64_t lo, hi; int r;
    r = s2a_window_prefence_range(0x7180000000ull, 29696 * MB, 70152 * MB, 0x8000000000ull, 0, &lo, &hi);
    CHECK(r == 1 && lo == 0x78c0000000ull && hi == 0x8000000000ull, "① 重占成乙（D-6ZMK）：围 %#llx–%#llx（回 %d）", (unsigned long long)lo, (unsigned long long)hi, r);
    r = s2a_window_prefence_range(0x7000000000ull, 34850 * MB, 32802 * MB, 0x8000000000ull, 0, &lo, &hi);
    CHECK(r == 0 && !lo && !hi, "② 甲：不围（回 %d）", r);
    r = s2a_window_prefence_range(0x7180000000ull, 0x8000000000ull - 0x7180000000ull, 70152 * MB, 0x8000000000ull, 0, &lo, &hi);
    CHECK(r == 0, "③ 乙、窗口顶到上界：不围（回 %d）", r);
    r = s2a_window_prefence_range(0x2000000000ull, 20480 * MB, 70152 * MB, 1ull << 36, 1, &lo, &hi);
    CHECK(r == 0, "④ 36 位款 2^36 以上的块：不围（回 %d）", r);
    r = s2a_window_prefence_range(0, 0, 70152 * MB, 0x8000000000ull, 0, &lo, &hi);
    CHECK(r == 0, "⑤ 没占到窗口：不围（回 %d）", r);
    printf("%s t_vawin_prefence：%d 处不符\n", bad ? "✗" : "✓", bad);
    return bad ? 1 : 0;
}
