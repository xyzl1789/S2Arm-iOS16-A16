// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// 夹具断言失败的统一退出：先冲掉全部输出流（stdout 里的读数也不丢），再 _exit 原退出码，不走 exit 的退出清理。
// 起因（12-02）：两级回放开着时录制线程还在用设备，exit 的 atexit / Vulkan 收尾与它竞争，高负载下进程崩溃（core dump）、
//   退出码不再是脚本判据要的 1 / 2（vertex-binding-batch 撤回对照 DQ=1 压测复现）。
#ifndef S2A_VK_DIE_H
#define S2A_VK_DIE_H
#include <stdio.h>
#include <unistd.h>
// 夹具等自己提交的 GPU 活用它：100 秒，比外层 timeout 120 秒短，失败时夹具还能打出等到哪；测超时 / 时限语义的调用不用它。
#define S2A_TEST_FENCE_NS 100000000000ull
static inline void s2a_vk_die(int rc) {
    fflush(NULL);
    _exit(rc);
}
#endif
