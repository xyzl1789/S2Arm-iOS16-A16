// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// t_xstack_snapstop：即时存档恢复的线程在 snap_thread_main 自己的宿主帧里重发快照里那层门（门帧 F 比切栈槽 top 高）。
//   期望手推（判据 = 「没有嵌套的宿主回调压在下面」）：刚登记 cur = top → 是；普通门帧 cur = top − 832 → 是；
//   恢复帧 cur = F → 是；F 下面还压着一层宿主回调（cur < F、又不是 top / top − 832）→ 否；回到游戏代码 cur 恢复 top → 是；没有客体栈的线程一律否
//   反证：① stop_boundary 不认 snapf → ③ 红（就是真机：线程 161 停不下来）；② snap_enter 不记 snapf → ③ 红
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
void sw_xstack_thread_init(uint64_t top, uint64_t gtop); void sw_xstack_thread_fini(void);
int sw_xstack_stop_boundary(void); void sw_xstack_snap_enter(uint64_t *F);
extern uint64_t g_xs_key;
int g_lazy_core;   // entry.S 引用、本测用不到
void gate_dispatch(void) {} void s2a_guest_return(void) {} void s2a_touch_body(void) {} void sw_thread_returned(void) {}
static int bad;
#define CHECK(c, ...) do { if (c) printf("✓ "); else { printf("✗ "); bad++; } printf(__VA_ARGS__); putchar('\n'); } while (0)
static void *run(void *arg) {
    int guest = (int)(intptr_t)arg;
    uint64_t F[832 / 8] __attribute__((aligned(16))); memset(F, 0, sizeof F);
    uint64_t here = ((uint64_t)__builtin_frame_address(0) - 0x4000) & ~0xfull;
    sw_xstack_thread_init(here, guest ? UINT64_MAX : 0);
    uint64_t *slot = pthread_getspecific((pthread_key_t)g_xs_key);
    if (!guest) {
        CHECK(!sw_xstack_stop_boundary(), "⑥ 没有客体栈的线程：刚登记也不算边界");
        F[816 / 8] = 1; sw_xstack_snap_enter(F);
        CHECK(!sw_xstack_stop_boundary(), "⑥ 没有客体栈的线程：恢复帧也不算边界");
        sw_xstack_thread_fini(); return NULL;
    }
    CHECK(sw_xstack_stop_boundary(), "① 刚登记 cur = top：是边界");
    slot[0] = here - 832; CHECK(sw_xstack_stop_boundary(), "② 普通门帧 cur = top - 832：是边界"); slot[0] = here;
    F[816 / 8] = 1; sw_xstack_snap_enter(F);
    CHECK(slot[0] == (uint64_t)(uintptr_t)F && F[808 / 8] == here && F[816 / 8] == (uint64_t)(uintptr_t)slot, "③ 进恢复帧：cur = F、旧 cur = top、槽回填");
    CHECK((uint64_t)(uintptr_t)F > here, "③ F 比 top 高（和 snap_thread_main 一样）");
    CHECK(sw_xstack_stop_boundary(), "③ 停在恢复帧 cur = F：是边界（不认就是真机上停不下来的线程 161）");
    slot[0] = (uint64_t)(uintptr_t)F - 4096; CHECK(!sw_xstack_stop_boundary(), "④ F 下面还压着一层宿主回调：不是边界");
    slot[0] = F[808 / 8]; CHECK(sw_xstack_stop_boundary(), "⑤ 回到游戏代码 cur 恢复 top：是边界");
    uint64_t G[832 / 8] __attribute__((aligned(16))); memset(G, 0, sizeof G); sw_xstack_snap_enter(G);
    CHECK(slot[0] == here, "⑦ 快照里这一层没切栈（[816] = 0）：不改 cur");
    sw_xstack_thread_fini(); return NULL;
}
int main(void) {
    for (int g = 1; g >= 0; g--) { pthread_t t; pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 1u << 20); pthread_create(&t, &a, run, (void *)(intptr_t)g); pthread_join(t, NULL); }
    printf("%s t_xstack_snapstop：%d 处不符\n", bad ? "✗" : "✓", bad); return bad != 0;
}
