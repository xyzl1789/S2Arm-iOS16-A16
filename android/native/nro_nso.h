// NRO → 改写器能吃的未压缩 NSO（安卓运行时现场改写用，android/native/nro_rewrite.c）。
//   与出包侧 runtime/rewriter/nro_to_nso.py 的 parse + to_nso 逐字节同口径（单测 android/tests/nro_nso_c_test.py 对拍）：
//   检查 NRO0 标记、头里大小 = 字节数、text / ro / data 三段从 0 起首尾相接、段长与 bss 按 4 KB 对齐、MOD0 偏移处有 MOD0；
//   出 0x100 字节 NSO 头（三段文件偏移 / 模块偏移 / 大小、bss、构建号、api 信息 / 动态串表 / 动态符号表）+ 整份 NRO 原样。
//   纯函数，不读环境、不写文件；运行时只有这一份 C 实现
#pragma once
#include <stddef.h>
#include <stdint.h>

// 0 = 成功：*out 为 malloc 出的 NSO（n + 0x100 字节，调用方 free），*bss_out = NRO 头里的 bss 大小；
// EINVAL = 不是合格 NRO（原因写进 err）；ENOMEM = 分配失败
int s2a_nro_to_nso(const uint8_t *nro, size_t n, uint8_t **out, size_t *out_n, uint64_t *bss_out, char *err, size_t err_n);
