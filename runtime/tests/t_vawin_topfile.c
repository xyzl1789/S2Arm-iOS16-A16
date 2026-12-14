// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// t_vawin_topfile：s2a_vm_top 在任何映射形状下都走得完（D-PAYE：起局停在「窗口外映射」那行，帧 0、满载一个核）。
//   vawin.c 里的 vm_region_recurse_64 换成本文件的 s2a_test_region：数调用次数，超过上限就退出（不靠等超时）。
//   摆法同 t_vawin_trimfar：窗口 32 GB、有远端段、收到 28 GB。期望手写：
//   ① 没盖文件：走得完；② 一块 32 GB 稀疏文件 MAP_SHARED 盖住原来整个窗口（文件后备整段模式），跨过窗口末：走得完；
//   ③ 同 ②，跨窗口末那块之后还有块（基址 + 33 GB 处另映 1 MB）：走得完且问到过它；
//   ④ 内核回值不前进（同一起点、长度 0 反复回）：有界退出；⑤ 内核回的末尾绕过 2^64（回绕）：有界退出
//   反证：窗口那支改回 a = whi → ② ③ 红；去掉 next <= cur 那行 → ④ ⑤ 红
#include "../src/native.h"
#include <mach/mach.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
__attribute__((constructor(100))) static void need(void) { setenv("S2A_WIN_NEED_MB", "30720", 1); setenv("S2A_IPHONE_VA", "0", 1); }   // 先于 vawin.c 的构造函数（101）
void s2a_vm_top(const char *);
enum { LIMIT = 200000 };   // 真机一次扫描是几百次到几千次；超过这个数 = 打转
static int mode; static unsigned calls; static uint64_t watch; static int saw;
kern_return_t s2a_test_region(vm_map_read_t t, vm_address_t *a, vm_size_t *sz, natural_t *d, vm_region_recurse_info_t info, mach_msg_type_number_t *cnt) {
    if (++calls > LIMIT) _exit(9);
    if (mode == 1 && calls > 3) { *a = 0x100000000ull; *sz = 0; memset(info, 0, sizeof(vm_region_submap_info_data_64_t)); return KERN_SUCCESS; }
    if (mode == 2 && calls > 3) { *a = 0x200000000ull; *sz = ~(vm_size_t)0 - 0x100; memset(info, 0, sizeof(vm_region_submap_info_data_64_t)); return KERN_SUCCESS; }
    kern_return_t r = vm_region_recurse_64(t, a, sz, d, info, cnt);
    if (r == KERN_SUCCESS && watch && *a <= watch && watch < *a + *sz) saw = 1;
    return r;
}
static int walk(int m, uint64_t w) {   // 1 = 走得完（w 非 0 时还要问到过 w 那块）
    pid_t c = fork(); if (c < 0) return 0;
    if (!c) { alarm(30); mode = m; calls = 0; watch = w; saw = 0; s2a_vm_top("单测"); _exit(w && !saw ? 8 : 0); }
    int st = 0; waitpid(c, &st, 0); return WIFEXITED(st) && !WEXITSTATUS(st);
}
int main(void) {
    int bad = 0; uint64_t b, n; s2a_window_get(&b, &n);
    if (!s2a_window_ok() || n != (32ull << 30)) { printf("✗ 窗口应占 32 GB，得 ok=%d %llu MB\n", s2a_window_ok(), (unsigned long long)(n >> 20)); return 1; }
    s2a_window_snap_late(0); s2a_window_trim(28ull << 30);
#define V(c, ...) do { if (!(c)) { printf("✗ " __VA_ARGS__); putchar('\n'); bad++; } } while (0)
    V(walk(0, 0), "① 没盖文件：没走完");
    char t[] = "/tmp/t_vawin_topfile_XXXXXX"; int fd = mkstemp(t); unlink(t);
    if (fd < 0 || ftruncate(fd, 32ll << 30) || mmap((void *)b, 32ull << 30, PROT_NONE, MAP_SHARED | MAP_FIXED, fd, 0) != (void *)b) { puts("✗ 稀疏文件盖窗口失败"); return 1; }
    V(walk(0, 0), "② 整段文件映射跨过窗口末：没走完（打转）");
    void *m = mmap((void *)(b + (33ull << 30)), 1u << 20, PROT_NONE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0);
    if (m != (void *)(b + (33ull << 30))) { puts("✗ 跨块后另映 1 MB 失败"); return 1; }
    V(walk(0, b + (33ull << 30) + 0x1000), "③ 跨窗口末那块之后还有块：没走完或没问到它");
    V(walk(1, 0), "④ 内核回值不前进：没有有界退出");
    V(walk(2, 0), "⑤ 内核回的末尾回绕：没有有界退出");
    printf("%s t_vawin_topfile：%d 处不符\n", bad ? "✗" : "✓", bad); return bad != 0;
}
