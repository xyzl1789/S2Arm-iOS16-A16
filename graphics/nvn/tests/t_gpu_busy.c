// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// GPU 忙累计（graphics/nvn/gfx/nvn/nvn_gpu_busy.h，hle_nvn.c 的 s2a_gpu_busy_ms 用）。期望手算：
//   ① 起局还没有读数：-1
//   ② 逐帧读数一直是 -1（后端没有时间戳，如安卓不支持时间戳的设备）：仍是 -1，不会变成 0
//   ③ 第一笔真实读数 4.5 ms 到了：4.5；之后再来 -1 的帧不入账，仍 4.5；再来 3.0：7.5
//   ④ 真实读数可以是 0（这一帧 GPU 上的段都是空段）：0 算读数，累计 0，不是 -1
// 反证：nvn_gpu_busy_ms 改回直接返回 ms（原 hle_nvn.c 的 g_gpu_busy_ms 从 0 起）→ ①② 红（报 0）
#include <stdio.h>
#include "nvn_gpu_busy.h"

static int n, bad;
#define CHECK(c, ...) do { n++; if (!(c)) { bad++; printf("没过 "); printf(__VA_ARGS__); printf("\n"); } } while (0)

int main(void) {
    nvn_gpu_busy b = {0};
    CHECK(nvn_gpu_busy_ms(&b) == -1, "① 没有读数 %.1f，期望 -1", nvn_gpu_busy_ms(&b));
    for (int i = 0; i < 600; i++) nvn_gpu_busy_add(&b, -1);
    CHECK(nvn_gpu_busy_ms(&b) == -1, "② 600 帧都没有读数 %.1f，期望 -1", nvn_gpu_busy_ms(&b));
    nvn_gpu_busy_add(&b, 4.5);
    CHECK(nvn_gpu_busy_ms(&b) == 4.5, "③ 第一笔 4.5 后 %.1f，期望 4.5", nvn_gpu_busy_ms(&b));
    nvn_gpu_busy_add(&b, -1);
    CHECK(nvn_gpu_busy_ms(&b) == 4.5, "③ 再来没有读数的帧 %.1f，期望 4.5", nvn_gpu_busy_ms(&b));
    nvn_gpu_busy_add(&b, 3.0);
    CHECK(nvn_gpu_busy_ms(&b) == 7.5, "③ 再来 3.0 后 %.1f，期望 7.5", nvn_gpu_busy_ms(&b));
    nvn_gpu_busy z = {0};
    nvn_gpu_busy_add(&z, 0);
    CHECK(nvn_gpu_busy_ms(&z) == 0, "④ 真实读数 0 后 %.1f，期望 0", nvn_gpu_busy_ms(&z));
    printf("%s t_gpu_busy：%d 项，%d 项没过\n", bad ? "✗" : "✓", n, bad);
    return bad != 0;
}
