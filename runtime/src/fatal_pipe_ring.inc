// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// 最近绑定的管线环（安卓 / 鸿蒙 / 苹果共用这一份；安卓经 crash_android_fatal.inc、苹果经 crash.c 引入）
//   为什么：崩溃不在建管线的线程上（安卓 Mali 甲族：GPU 取指令页错后驱动在自己的线程里崩；苹果：Metal 驱动 / 编译线程里崩），
//   doing= 现场注记带不出管线身份。命令录制线程每次真换游戏管线记一笔（图形 a = vs、b = fs 程序键；计算 a = cs），全局 16 格；
//   任何线程的崩溃行尾带 recent=最近 8 条（新在前）：图形「<vs>:<fs>」、计算「cs<cs>」，键按 16 位十六进制写。
//   写端只做原子与定长存储（不加锁、不分配）；读端只读内存，按序号核对整格写完才打（写到一半 / 读时被覆盖的格跳过），信号处理里可调
#ifndef S2A_FATAL_PIPE_RING_INC
#define S2A_FATAL_PIPE_RING_INC
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

#define S2A_FATAL_PIPE_RING 16
#define S2A_FATAL_PIPE_SHOW 8
#define S2A_FATAL_PIPE_TEXT 320   // " recent=" 8 + 8 条 ×（16 + 1 + 16 + 逗号 1）= 280，留余量
static struct { _Atomic uint64_t seq; uint64_t a, b; uint8_t compute; } g_fatal_pipe[S2A_FATAL_PIPE_RING];
static _Atomic uint64_t g_fatal_pipe_n;
void s2a_fatal_pipe_note(uint64_t a, uint64_t b, int compute) {
    const uint64_t n = atomic_fetch_add_explicit(&g_fatal_pipe_n, 1, memory_order_relaxed) + 1;
    const unsigned i = (unsigned)(n % S2A_FATAL_PIPE_RING);
    atomic_store_explicit(&g_fatal_pipe[i].seq, 0, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    g_fatal_pipe[i].a = a; g_fatal_pipe[i].b = b; g_fatal_pipe[i].compute = (uint8_t)(compute != 0);
    atomic_store_explicit(&g_fatal_pipe[i].seq, n, memory_order_release);
}
// 写进 out（cap 字节，含结尾 0）：「 recent=…」；还没记过 → 空串。返回写的字节数（不含结尾 0）
size_t s2a_fatal_pipe_recent(char *out, size_t cap) {
    static const char hx[] = "0123456789abcdef";
    size_t o = 0;
    if (!out || !cap) return 0;
#define S2A_FPR_CH(c) do { if (o + 1 < cap) out[o++] = (c); } while (0)
#define S2A_FPR_STR(s) do { for (const char *p_ = (s); *p_; ++p_) S2A_FPR_CH(*p_); } while (0)
#define S2A_FPR_HEX(v) do { for (int s_ = 60; s_ >= 0; s_ -= 4) S2A_FPR_CH(hx[((v) >> s_) & 15]); } while (0)
    const uint64_t n = atomic_load_explicit(&g_fatal_pipe_n, memory_order_acquire);
    int shown = 0;
    for (uint64_t k = 0; k < S2A_FATAL_PIPE_SHOW && k < n; ++k) {
        const uint64_t s = n - k; const unsigned i = (unsigned)(s % S2A_FATAL_PIPE_RING);
        if (atomic_load_explicit(&g_fatal_pipe[i].seq, memory_order_acquire) != s) continue;
        const uint64_t a = g_fatal_pipe[i].a, b = g_fatal_pipe[i].b; const int c = g_fatal_pipe[i].compute;
        atomic_thread_fence(memory_order_acquire);
        if (atomic_load_explicit(&g_fatal_pipe[i].seq, memory_order_relaxed) != s) continue;   // 读的时候被覆盖：跳过
        S2A_FPR_STR(shown++ ? "," : " recent=");
        if (c) { S2A_FPR_STR("cs"); S2A_FPR_HEX(a); }
        else { S2A_FPR_HEX(a); S2A_FPR_CH(':'); S2A_FPR_HEX(b); }
    }
#undef S2A_FPR_CH
#undef S2A_FPR_STR
#undef S2A_FPR_HEX
    out[o] = 0;
    return o;
}
#endif
