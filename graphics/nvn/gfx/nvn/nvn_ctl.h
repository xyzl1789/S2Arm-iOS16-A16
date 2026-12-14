// 着色器控制段两种布局的读法，宿主唯一一处：hle_nvn.c（SetShaders / Bind 的代码长、控制段长、阶段）、安卓 android/native/direct/source_store.c（源快照的长度下限、c1 常量段）、
//   android/native/nvn/shader_survey.c 共用；单测 graphics/nvn/tests/t_nvn_ctl.c 按手写的控制段字节对拍。
//   Switch 1（NVN1）：控制段 0x760..0x880 字节（nvn_key.h），代码区长 +0x704，c1 常量段 [+0x700, +0x704)（相对代码区起点，同 graphics/tools/direct/dsh/Dsh.cs JobFor），
//     阶段看代码区的 NVN 图形头（魔数 0x12345678 + SPH 字的阶段位；不是图形头的是计算）。
//   Switch 2（NVN2，nvn2.h）：控制段 0xd8 / 0xe0 字节，代码区长 +0x44，c1 常量段 [+0x40, +0x44)（同 Dsh.cs Nvn2Job），阶段 = +0x56（nvn2_ctl_stage）。
//     NVN2 代码区直接以 SPH 起头、没有 0x12345678 头：按 NVN1 读，阶段一律成了计算、代码长读到控制段之外（#2538：安卓 Switch 2 款全部绘制被跳过、黑屏）。
//   v2 = 调用方认定的布局：宿主进程按 nvn2_on() && nvn2_ctl；只拿到字节、没有进程平台标志的（源快照）按 nvn_ctl_v2_bytes。
#pragma once
#include <stdint.h>
#include <string.h>
#include "nvn2.h"
#include "nvn_key.h"

static inline uint32_t nvn_ctl_u32(const void *control, uint32_t at) { uint32_t v; memcpy(&v, (const uint8_t *)control + at, 4); return v; }
// 代码区长度（键哈希、翻译、源快照拷的那一段）
static inline uint32_t nvn_ctl_code_len(const void *control, int v2) { return v2 ? nvn2_code_len(control) : nvn_ctl_u32(control, 0x704); }
// 控制段最短的合法长度：NVN2 0xd8，NVN1 0x760（+0x20 自描述的短控制段）
static inline uint32_t nvn_ctl_min_len(int v2) { return v2 ? (uint32_t)NVN2_CTL_MIN : (uint32_t)NVN_KEY_CTL_MIN; }
// c1 常量段 [*c1o, *c1e)，偏移相对代码区起点（控制段要读得到 nvn_ctl_c1_need 字节）
static inline uint32_t nvn_ctl_c1_need(int v2) { return v2 ? 0x48u : 0x708u; }
static inline void nvn_ctl_c1(const void *control, int v2, uint32_t *c1o, uint32_t *c1e) {
    *c1o = nvn_ctl_u32(control, v2 ? 0x40 : 0x700); *c1e = nvn_ctl_u32(control, v2 ? 0x44 : 0x704);
}
// 计算阶段的线程组 local[3] 与共享内存字节（未对齐）：NVN1 +0x748 / +0x74c / +0x750、+0x754；NVN2 +0x58 / +0x5c / +0x60、+0x64（translator/ns2_shaders.py compute_facts，
//   同 C# graphics/tools/direct/nvn2/Nvn2Control.cs Compute）。两种布局都是「线程组三字 + 共享内存一字」连排；控制段要读得到 nvn_ctl_cs_need 字节
static inline uint32_t nvn_ctl_cs_need(int v2) { return v2 ? 0x68u : 0x758u; }
static inline void nvn_ctl_cs(const void *control, int v2, uint32_t local[3], uint32_t *shared) {
    uint32_t at = v2 ? 0x58u : 0x748u;
    local[0] = nvn_ctl_u32(control, at); local[1] = nvn_ctl_u32(control, at + 4); local[2] = nvn_ctl_u32(control, at + 8);
    *shared = nvn_ctl_u32(control, at + 12);
}
// 只有 n 字节控制段、没有进程平台标志时认 NVN2：魔数 / 版本对、长度落在 NVN2 段的范围（NVN1 控制段至少 0x760 字节，不会认成 NVN2）
static inline int nvn_ctl_v2_bytes(const void *control, uint32_t n) { return control && n >= NVN2_CTL_MIN && n <= NVN2_CTL_COPY && nvn2_ctl(control); }

// 阶段号（宿主口径 0 vs / 1 fs / 2 gs / 3 tcs / 4 tes / 5 cs；NVN2 的任务 / 网格 6 / 7 落在 3 / 4，同 BindProgram 的阶段位 nvn2_stage_bits），认不出 -1。
//   control 读得到 nctl 字节、code 读得到 ncode 字节（调用方保证；Bind 时用自持的控制段 + 当时已映射的代码区，不再解引用游戏的控制段）
static inline int nvn_ctl_stage(const void *control, uint32_t nctl, int v2, const void *code, uint32_t ncode) {
    if (!control || !code || ncode < 4 || ncode >= (1u << 24)) return -1;
    if (v2) {
        if (nctl < 0x57) return -1;
        int st = nvn2_ctl_stage(control, code, ncode);
        return st < 0 ? -1 : nvn2_stage_host(st);
    }
    if (nctl < 0x708) return -1;
    const uint8_t *cd = (const uint8_t *)code;
    static const uint8_t gfx_magic[4] = { 0x78, 0x56, 0x34, 0x12 };
    if (memcmp(cd, gfx_magic, 4)) return 5;   // 不是图形头 = compute
    if (ncode < 0x34) return -1;               // 图形头还没到 stage 字段
    uint32_t w; memcpy(&w, cd + 0x30, 4);
    int t = (int)((w >> 10) & 0xf);
    if (t == 0 && (w & 0x1f) == 1) t = 1;
    switch (t) { case 1: return 0; case 5: return 1; case 4: return 2; case 2: return 3; case 3: return 4; default: return -1; }
}
