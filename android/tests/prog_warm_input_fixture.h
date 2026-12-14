// 程序预热清单用例共用的夹具：造一份能编码的规范输入（S2AI1），给出它在某个翻译器闭包 / profile 下的身份。
// 清单每条要带规范输入原文、身份 = SHA-256(原文)，载入时按本局闭包重算——用例里的身份因此不能再随手编，要真算。
// 期望值只用编码器（direct/input_identity.c）与 runtime/src/s2a_sha256.c 算，不调被测的清单模块。
// 链接：direct/input_identity.c、direct/texture_facts.c、runtime/src/s2a_sha256.c。
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "direct/input_identity.h"
#include "../../runtime/src/s2a_sha256.h"

// n：区分输入的序号（进各阶段完整源摘要与 ubo_use）；mask：阶段掩码（1 / 3 / 7 图形，32 计算）；keys：各阶段 8 字节阶段键（与清单记录的 keys 同序，NULL = 全 0）。
// closure 为 NULL 时编成存盘形式（闭包空串、profile 摘要与 directABI 置 0，profile / abi 参数不用）。返回编码长度，失败 0。
static inline size_t fx_encode(uint32_t n, uint32_t mask, const uint8_t (*keys)[8], const char *closure, const char *profile, int abi,
                               uint8_t *buf, size_t cap) {
    struct s2a_compile_graphics_src gfx;
    memset(&gfx, 0, sizeof gfx);
    struct s2a_input_identity id;
    memset(&id, 0, sizeof id);
    id.direct_abi = closure ? abi : 0;
    id.translator_closure = closure ? closure : "";
    if (closure && profile) { s2a_sha256 h; s2a_sha256_init(&h); s2a_sha256_update(&h, profile, strlen(profile)); s2a_sha256_final(&h, id.profile_sha); }
    id.stage_mask = mask == 32u ? 0x20u : mask;
    unsigned stages = 0;
    for (uint32_t m = id.stage_mask; m; m >>= 1) stages += m & 1u;
    id.source_present = (uint8_t)((1u << stages) - 1u);
    for (unsigned i = 0; i < stages; i++) {
        if (keys && i < 3) memcpy(id.keys[i], keys[i], 8);
        for (int b = 0; b < 32; b++) id.source_sha[i][b] = (uint8_t)(n * 13u + i * 7u + (uint32_t)b + 1u);
        id.source_code_bytes[i] = 0x100u + n; id.source_control_bytes[i] = 0x380u;
        id.ubo_use[i] = (n & 0xFu) | 1u;
    }
    id.texture_array_length = 4096; id.sampler_array_length = 4096;
    if (id.stage_mask == 0x20u) { id.compute_has_unaligned_ssbo = 1; id.compute_unaligned_ssbo = (int)(n & 1u); }
    gfx.rt_count = 1;
    gfx.topology = "Triangles";
    id.gfx = &gfx;
    size_t len = 0;
    return s2a_input_identity_encode(&id, buf, cap, &len) ? 0 : len;
}
static inline void fx_sha(const void *p, size_t n, uint8_t out[32]) {
    s2a_sha256 h; s2a_sha256_init(&h); s2a_sha256_update(&h, p, n); s2a_sha256_final(&h, out);
}
// 身份 = SHA-256(按 closure / profile 编码的原文)。
static inline int fx_identity(uint32_t n, uint32_t mask, const uint8_t (*keys)[8], const char *closure, const char *profile, int abi, uint8_t out[32]) {
    uint8_t buf[S2A_INPUT_IDENTITY_MAX];
    size_t len = fx_encode(n, mask, keys, closure, profile, abi, buf, sizeof buf);
    if (!len) return -1;
    fx_sha(buf, len, out);
    return 0;
}
// 原文的一份堆上拷贝（note 的调用方要在调用期间保持它有效；用例里不回收）。
static inline const uint8_t *fx_input_dup(uint32_t n, uint32_t mask, const uint8_t (*keys)[8], const char *closure, const char *profile, int abi, uint32_t *len_out) {
    uint8_t buf[S2A_INPUT_IDENTITY_MAX];
    size_t len = fx_encode(n, mask, keys, closure, profile, abi, buf, sizeof buf);
    uint8_t *p = len ? (uint8_t *)malloc(len) : NULL;
    if (p) memcpy(p, buf, len);
    *len_out = p ? (uint32_t)len : 0;
    return p;
}
// 设备键（宿主口径的独立实现）：profile 原文去掉 "translatorClosure" / "profileHash" 两个字符串值后的 SHA-256。
//   用例的 profile 是紧凑 JSON（"键":"值"，值里没有引号与反斜杠）或不含这两个键的普通串。
static inline void fx_device_key(const char *profile, uint8_t out[32]) {
    char tmp[1024]; size_t o = 0;
    const char *p = profile;
    while (*p && o + 1 < sizeof tmp) {
        if (!strncmp(p, "\"translatorClosure\":\"", 21) || !strncmp(p, "\"profileHash\":\"", 15)) {
            size_t kl = p[1] == 't' ? 21 : 15;
            memcpy(tmp + o, p, kl); o += kl; p += kl;
            while (*p && *p != '"') p++;   // 值丢掉，收尾引号照抄
            continue;
        }
        tmp[o++] = *p++;
    }
    fx_sha(tmp, o, out);
}
