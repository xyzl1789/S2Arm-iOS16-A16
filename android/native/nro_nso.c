// NRO → 未压缩 NSO（口径见 nro_nso.h；与 runtime/rewriter/nro_to_nso.py parse / to_nso 逐字节同）
#include "nro_nso.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

int s2a_nro_to_nso(const uint8_t *nro, size_t n, uint8_t **out, size_t *out_n, uint64_t *bss_out, char *err, size_t err_n) {
    *out = NULL; *out_n = 0;
#define BAD(...) do { if (err && err_n) snprintf(err, err_n, __VA_ARGS__); return EINVAL; } while (0)
    if (!nro || n < 0x80 || memcmp(nro + 0x10, "NRO0", 4)) BAD("不是 NRO（缺 NRO0 标记）");
    uint32_t size = rd32(nro + 0x18), seg[3][2], bss = rd32(nro + 0x38);
    for (int i = 0; i < 3; i++) { seg[i][0] = rd32(nro + 0x20 + i * 8); seg[i][1] = rd32(nro + 0x24 + i * 8); }
    if (size != n) BAD("头里的大小 %#x ≠ 文件 %#zx", size, n);
    // 同 Python 的整数比较：不回绕（三段相加用 64 位）
    uint64_t to = seg[0][0], ts = seg[0][1], ro = seg[1][0], rs = seg[1][1], dof = seg[2][0], ds = seg[2][1];
    if (to != 0 || ro != ts || dof != ro + rs || dof + ds != size) BAD("三段不连续");
    if ((ts | rs | ds | bss) & 0xfff) BAD("段 / bss 没按 4 KB 对齐");
    uint32_t m0 = rd32(nro + 4);
    if ((uint64_t)m0 + 4 > n || memcmp(nro + m0, "MOD0", 4)) BAD("MOD0 偏移 %#x 处没有 MOD0", m0);
#undef BAD
    uint8_t *nso = calloc(1, n + 0x100);
    if (!nso) return ENOMEM;
    memcpy(nso, "NSO0", 4);   // 版本 0、flags 0（三段都不压缩、不校验哈希）
    uint32_t fo = 0x100;
    for (int i = 0; i < 3; i++) {
        wr32(nso + 0x10 + i * 0x10, fo); wr32(nso + 0x14 + i * 0x10, seg[i][0]); wr32(nso + 0x18 + i * 0x10, seg[i][1]);
        wr32(nso + 0x60 + i * 4, seg[i][1]);
        fo += seg[i][1];
    }
    wr32(nso + 0x3c, bss);
    memcpy(nso + 0x40, nro + 0x40, 0x20);   // 构建号
    memcpy(nso + 0x88, nro + 0x68, 0x18);   // api 信息 / 动态串表 / 动态符号表（相对 ro）
    memcpy(nso + 0x100, nro, n);
    *out = nso; *out_n = n + 0x100; if (bss_out) *bss_out = bss;
    return 0;
}
