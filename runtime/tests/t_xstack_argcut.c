// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
#define _XOPEN_SOURCE 700
#define _DARWIN_C_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>
#include <signal.h>
#include <string.h>
#include <sys/wait.h>
#include <ucontext.h>
#include "s2a_t_result.h"

void *sw_xstack_wrap(const char *name, void *fn);
void sw_xstack_thread_init(uint64_t top, uint64_t gtop);
void sw_xstack_thread_fini(void);
int sw_xstack_argcopy_cut(uint64_t *pc);
uint64_t sw_xstack_argcut_count(void);
int g_lazy_core;
void gate_dispatch(void) {}
void s2a_guest_return(void) {}
void s2a_touch_body(void) {}
void sw_thread_returned(void) {}

__attribute__((noinline)) static uint64_t raw20(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5, uint64_t a6, uint64_t a7,
                                                uint64_t a8, uint64_t a9, uint64_t a10, uint64_t a11, uint64_t a12, uint64_t a13, uint64_t a14, uint64_t a15,
                                                uint64_t a16, uint64_t a17, uint64_t a18, uint64_t a19) {
    return a0 + a1 + a2 + a3 + a4 + a5 + a6 + a7 + a8 + a9 + a10 + a11 + a12 + a13 + a14 + a15 + a16 + a17 + a18 + a19;
}

__attribute__((naked, used)) void guest_invoke(void *fn, const uint64_t *regs, const uint64_t *stack) {
    __asm__ volatile(
        "mov x16, x0\n mov x10, x1\n mov x11, x2\n mov x19, x30\n sub sp, sp, #16\n"
        "ldr x0, [x10, #0]\n ldr x1, [x10, #8]\n ldr x2, [x10, #16]\n ldr x3, [x10, #24]\n"
        "ldr x4, [x10, #32]\n ldr x5, [x10, #40]\n ldr x6, [x10, #48]\n ldr x7, [x10, #56]\n"
        "ldr x9, [x11, #0]\n str x9, [sp, #0]\n"
        "ldr x9, [x11, #8]\n str x9, [sp, #8]\n"
        "ldr x9, [x11, #16]\n str x9, [sp, #16]\n"
        "ldr x9, [x11, #24]\n str x9, [sp, #24]\n"
        "ldr x9, [x11, #32]\n str x9, [sp, #32]\n"
        "ldr x9, [x11, #40]\n str x9, [sp, #40]\n"
        "ldr x9, [x11, #48]\n str x9, [sp, #48]\n"
        "ldr x9, [x11, #56]\n str x9, [sp, #56]\n"
        "ldr x9, [x11, #64]\n str x9, [sp, #64]\n"
        "ldr x9, [x11, #72]\n str x9, [sp, #72]\n"
        "ldr x9, [x11, #80]\n str x9, [sp, #80]\n"
        "ldr x9, [x11, #88]\n str x9, [sp, #88]\n"
        "blr x16\n"
        "add sp, sp, #16\n"
        "mov x30, x19\n"
        "ret\n");
}

static uint64_t call_on_guest(void *fn, const uint64_t *regs, const uint64_t *stack, uint64_t guest_sp, int *sp_ok) {
    uint64_t host_sp = 0, after = 0, result = 0;
    __asm__ volatile("mov %[h], sp" : [h] "=r"(host_sp));
    __asm__ volatile(
        "mov x0, %[fn]\n mov x1, %[regs]\n mov x2, %[stack]\n"
        "mov sp, %[guest]\n"
        "bl _guest_invoke\n"
        "mov sp, %[host]\n"
        "mov %[after], sp\n"
        "mov %[result], x0\n"
        : [after] "=&r"(after), [result] "=&r"(result)
        : [fn] "r"(fn), [regs] "r"(regs), [stack] "r"(stack), [guest] "r"(guest_sp), [host] "r"(host_sp)
        : "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x19", "memory", "cc");
    *sp_ok = host_sp == after; return result;
}


// D-PNN6：切栈桩从客体 sp 起盲拷 256 字节栈参数；sp 离这段栈的顶只剩 0xd0、栈顶外紧挨不可读页时，拷到第 0xd0 字节缺页。
//   修法：崩溃处理在没人认领时问 sw_xstack_argcopy_cut，pc 正是那条读就改到拷完处——12 个栈参数（96 字节）都在可读栈里，调用照常、结果对。
//   负对照（子进程）：缺页处理不问它 → 那条读缺页、子进程按崩溃退出（证明本场景确实撞到不可读页，不是没测到）
static int g_nocut;
static void on_fault(int sig, siginfo_t *si, void *ctx) {
    (void)sig; (void)si;
    if (!g_nocut && sw_xstack_argcopy_cut((uint64_t *)&((ucontext_t *)ctx)->uc_mcontext->__ss.__pc)) return;
    _exit(7);
}
static uint64_t run(int gtop_mode, int *sp_ok) {
    long page = sysconf(_SC_PAGESIZE);
    uint8_t *m = mmap(NULL, (size_t)page * 4, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (m == MAP_FAILED) { perror("mmap"); _exit(2); }
    if (mprotect(m + page * 2, (size_t)page * 2, PROT_NONE)) { perror("mprotect"); _exit(2); }
    uint64_t top = (uint64_t)(m + page * 2), guest_sp = top - 0xd0;   // 栈顶外两页不可读
    uint64_t host_top = ((uint64_t)&host_top - 0x8000) & ~15ull;
    // gtop_mode 0：槽里客体栈顶 0（不限）；1：线程栈顶远在上方（游戏在自建小栈上跑，封顶管不到）
    sw_xstack_thread_init(host_top, gtop_mode ? top + (uint64_t)page * 64 : 0);
    uint64_t regs[8], stack[12];
    for (int i = 0; i < 8; i++) regs[i] = (uint64_t)i + 1;
    for (int i = 0; i < 12; i++) stack[i] = (uint64_t)i + 9;
    void *stub = sw_xstack_wrap("xstack_argcut", (void *)raw20);
    uint64_t got = call_on_guest(stub, regs, stack, guest_sp, sp_ok);
    sw_xstack_thread_fini(); munmap(m, (size_t)page * 4); return got;
}
int main(void) {
    struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_sigaction = on_fault; sa.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &sa, NULL); sigaction(SIGBUS, &sa, NULL);
    int bad = 0;
    pid_t c = fork();
    if (c == 0) { g_nocut = 1; int ok; run(0, &ok); _exit(0); }
    int st = 0; waitpid(c, &st, 0);
    int neg = WIFEXITED(st) && WEXITSTATUS(st) == 7;
    printf("%s 负对照：缺页处理不改 pc → 拷栈参数读到不可读页缺页（子进程退出码 %d，期望 7）\n", neg ? "✓" : "✗", WIFEXITED(st) ? WEXITSTATUS(st) : -1);
    bad += !neg;
    for (int mode = 0; mode < 2; mode++) {
        uint64_t n0 = sw_xstack_argcut_count(); int sp_ok = 0;
        uint64_t got = run(mode, &sp_ok);
        uint64_t n = sw_xstack_argcut_count() - n0;
        int b = got != 210 || !sp_ok || n != 1;
        printf("%s %s：sp 离栈顶 0xd0、栈顶外不可读，20 个参数合计 210 → %llu，sp 恢复=%s，按拷完处理 %llu 次（期望 1）\n", b ? "✗" : "✓",
               mode ? "线程栈顶在上方（自建小栈）" : "客体栈顶不限", (unsigned long long)got, sp_ok ? "是" : "否", (unsigned long long)n);
        bad += b;
    }
    uint64_t other = 0x1234;
    int b = sw_xstack_argcopy_cut(&other) != 0 || other != 0x1234;
    printf("%s 别处的缺页不认领：pc 不是拷参数那条读 → 回 0、pc 不动\n", b ? "✗" : "✓");
    bad += b;
    return S2A_T_RESULT("t_xstack_argcut", bad);
}
