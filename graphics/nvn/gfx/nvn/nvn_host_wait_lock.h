// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// 取宿主锁、争用时对停世界可见（hle_nvn.c xq_lock 用；只用 pthread，单测 graphics/nvn/tests/t_host_wait_lock.c）。
// 先 trylock；拿不到就登记「宿主侧安全等待」（begin：等锁期间不碰游戏内存，停世界不等它）再阻塞，等锁空出来。
// 撤销登记（end）要过返回屏障、取回虚拟核：有停世界时在那里停驻、核被占时在那里等。所以先放锁再撤销、撤销后重新 trylock：
//   持着锁撤销 = 持着这把锁停驻 / 等核。别的线程重取这把锁时（例如 pthread_cond_timedwait 醒来那一下）没登记安全等待，
//   回不了安全点，停世界等到预算耗尽（S2Harmony H-STW2S：取图等上屏的游戏线程未停稳 1/53，2 秒到期，重试第 2 次过）；
//   持锁等核也会和持核等锁的线程互等。begin / end 为空（没有这类事务的平台）时等同直接加锁。
// 负对照 -DHWL_MUTANT_END_HOLDING：拿到锁再撤销（改前写法），单测 ② 必红。
#pragma once
#include <pthread.h>
static inline void nvn_host_wait_lock(pthread_mutex_t *m, void (*begin)(void), void (*end)(void)) {
    while (pthread_mutex_trylock(m)) {
        if (begin) begin();
        pthread_mutex_lock(m);     // 登记着等锁空出来
#ifndef HWL_MUTANT_END_HOLDING
        pthread_mutex_unlock(m);   // 不持锁撤销（可能停驻 / 等核），回头重新 trylock
        if (end) end();
#else
        if (end) end();
        return;
#endif
    }
}
