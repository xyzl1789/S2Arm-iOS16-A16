// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// 取宿主锁、争用时登记安全等待（graphics/nvn/gfx/nvn/nvn_host_wait_lock.h，hle_nvn.c xq_lock 用）。期望手算：
//   ① 无争用：一次 trylock 拿到，不登记（begin / end 各 0 次）
//   ② 争用：主线程持锁时取锁者阻塞期间登记着（begin 1 次、在登记里），主线程放锁后取锁者拿到锁；
//      撤销登记（end）时取锁者不持这把锁（锁是检错型，本线程持着时再取回 EDEADLK，别的线程持着就等它放、不误判）：持锁撤销 0 次
//   ③ 撤销里停驻 50 ms（模拟停世界）期间，别的线程能拿到这把锁（改前写法下它被挡到停驻结束）
// 反证：-DHWL_MUTANT_END_HOLDING（拿到锁再撤销）→ ②③ 红
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>
#include "nvn_host_wait_lock.h"

static int n, bad;
#define CHECK(c, ...) do { n++; if (!(c)) { bad++; printf("没过 "); printf(__VA_ARGS__); printf("\n"); } } while (0)
static pthread_mutex_t g_m;
static _Atomic int g_begin, g_end, g_in, g_end_holding, g_park_ms;
static _Atomic uint64_t g_other_got;
static uint64_t now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000; }
static void begin(void) { atomic_fetch_add(&g_begin, 1); atomic_store(&g_in, 1); }
static void end(void) {
    atomic_fetch_add(&g_end, 1); atomic_store(&g_in, 0);
    if (pthread_mutex_lock(&g_m) == EDEADLK) atomic_fetch_add(&g_end_holding, 1); else pthread_mutex_unlock(&g_m);
    int ms = atomic_load(&g_park_ms); if (ms) usleep((useconds_t)ms * 1000);   // 模拟撤销时撞上停世界、在屏障里停驻
}
static void *taker(void *x) { (void)x; nvn_host_wait_lock(&g_m, begin, end); pthread_mutex_unlock(&g_m); return NULL; }
static void *other(void *x) { (void)x; pthread_mutex_lock(&g_m); atomic_store(&g_other_got, now_ms()); pthread_mutex_unlock(&g_m); return NULL; }
static void wait_in(void) { uint64_t t0 = now_ms(); while (!atomic_load(&g_in) && now_ms() - t0 < 1000) usleep(100); }

int main(void) {
    pthread_mutexattr_t ma; pthread_mutexattr_init(&ma); pthread_mutexattr_settype(&ma, PTHREAD_MUTEX_ERRORCHECK); pthread_mutex_init(&g_m, &ma);
    nvn_host_wait_lock(&g_m, begin, end); pthread_mutex_unlock(&g_m);
    CHECK(atomic_load(&g_begin) == 0 && atomic_load(&g_end) == 0, "① 无争用登记 %d / 撤销 %d，期望 0 / 0", atomic_load(&g_begin), atomic_load(&g_end));

    pthread_mutex_lock(&g_m); pthread_t t; pthread_create(&t, NULL, taker, NULL); wait_in();
    int seen_in = atomic_load(&g_in); pthread_mutex_unlock(&g_m); pthread_join(t, NULL);
    CHECK(seen_in == 1 && atomic_load(&g_begin) == 1 && atomic_load(&g_end) == 1 && atomic_load(&g_end_holding) == 0,
          "② 争用：阻塞期间登记着 %d、登记 %d / 撤销 %d 次，持锁撤销 %d 次（期望 1、1 / 1、0）", seen_in, atomic_load(&g_begin), atomic_load(&g_end), atomic_load(&g_end_holding));

    atomic_store(&g_park_ms, 50); atomic_store(&g_in, 0);
    pthread_mutex_lock(&g_m); pthread_create(&t, NULL, taker, NULL); wait_in();
    pthread_mutex_unlock(&g_m); usleep(5000);   // 取锁者此刻在撤销里停驻（50 ms）
    uint64_t o0 = now_ms(); pthread_t o; pthread_create(&o, NULL, other, NULL); pthread_join(o, NULL);
    uint64_t waited = atomic_load(&g_other_got) - o0; pthread_join(t, NULL);
    CHECK(waited < 30, "③ 取锁者在撤销里停驻期间别的线程取锁用 %llu ms（期望 < 30，停驻 50 ms）", (unsigned long long)waited);

    printf("%s t_host_wait_lock：%d 项%s\n", bad ? "✗" : "✓", n, bad ? "有红" : "全过");
    return bad != 0;
}
