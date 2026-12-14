// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// t_snap_rw_file：即时存档恢复放开内存（svc_mem.c snap_rw）先定后备：匿名预算 64 MB、恢复要放开 160 MB（快照 > 预算）。
//   窗口按 32 MB 分块（vawin.c GCHUNK），期望手推：头两块（64 MB）匿名、其余三块（96 MB）进文件；放开后按 load_mem 的做法写回——
//   文件块直接 pwrite 进后备文件、匿名块经映射写——再经映射逐页读，内容逐页相同；实占涨幅 < 预算 + 余量（撤 GUEST_COMMIT 整片匿名 = 160 MB）
//   反证：snap_rw 里撤掉 GUEST_COMMIT → ① ③ 红（② 内容照样对，只是都在匿名里）
#include "../src/native.h"
#include <mach/mach.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
__attribute__((constructor(100))) static void need(void) {   // 先于 vawin.c 的构造函数（101）
    setenv("S2A_WIN_NEED_MB", "63488", 1); setenv("S2A_GUEST_FILE", "1", 1); setenv("S2A_GUEST_FILE_MIN_FREE_MB", "1", 1); setenv("S2A_GUEST_FILE_ANON_BUDGET_MB", "64", 1);
    unsetenv("S2A_GUEST_FILE_CARVE");
}
int s2a_test_snap_rw(uint64_t lo, uint64_t hi);
static int bad;
#define MB (1ull << 20)
#define CHECK(c, ...) do { if (c) printf("✓ "); else { printf("✗ "); bad++; } printf(__VA_ARGS__); putchar('\n'); fflush(stdout); } while (0)
static uint64_t fp(void) { task_vm_info_data_t i; mach_msg_type_number_t c = TASK_VM_INFO_COUNT; task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&i, &c); return i.phys_footprint; }
static uint8_t pat(uint64_t off) { return (uint8_t)(1 + (off / 16384) % 251); }
int main(void) {
    if (!s2a_window_ok() || s2a_guest_fd() < 0) { printf("✗ t_snap_rw_file：窗口 / 后备文件没接上\n"); return 1; }
    uint64_t b, n; s2a_window_get(&b, &n); const uint64_t A = b + (4ull << 30), LEN = 160 * MB;
    uint64_t f0 = fp();
    CHECK(s2a_test_snap_rw(A + 100, A + LEN - 100) == 0, "放开 160 MB 成功（边界按宿主页外扩）");
    unsigned anon = 0, file = 0;
    for (uint64_t o = 0; o < LEN; o += 32 * MB) { if (s2a_guest_in_file(A + o, 16384)) file++; else anon++; }
    CHECK(anon == 2 && file == 3, "① 五块里匿名 2 块（64 MB = 预算）、文件 3 块（得 匿名 %u 文件 %u）", anon, file);
    for (uint64_t o = 0; o < LEN; o += 16384) {
        uint8_t v = pat(o); uint8_t pg[16384]; memset(pg, v, sizeof pg);
        if (s2a_guest_in_file(A + o, 16384)) { if (pwrite(s2a_guest_fd(), pg, sizeof pg, (off_t)(A + o - b)) != (ssize_t)sizeof pg) { printf("✗ pwrite\n"); return 1; } }
        else memcpy((void *)(uintptr_t)(A + o), pg, sizeof pg);
    }
    uint64_t wrong = 0;
    for (uint64_t o = 0; o < LEN; o += 16384) { const uint8_t *p = (const uint8_t *)(uintptr_t)(A + o); for (unsigned k = 0; k < 16384; k += 4096) wrong += p[k] != pat(o); }
    CHECK(wrong == 0, "② 写回后逐页经映射读：%llu 页里不对 %llu 处", (unsigned long long)(LEN / 16384), (unsigned long long)wrong);
    long long grew = (long long)fp() - (long long)f0;
    CHECK(grew < (long long)(64 + 40) * (long long)MB, "③ 实占涨 %lld MB（预算 64 MB + 余量 40 MB 以内；整片匿名会涨约 160 MB）", grew >> 20);
    printf("%s t_snap_rw_file：%d 处不符\n", bad ? "✗" : "✓", bad); return bad != 0;
}
