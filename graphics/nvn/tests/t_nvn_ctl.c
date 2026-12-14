// nvn_ctl.h（着色器控制段两种布局的读法）：阶段、代码区长、控制段下限、c1 常量段、只凭字节认 NVN2。纯 C，不需要 GPU / 游戏。
// 期望值不跑被测实现得出，按布局手写：
//   NVN2（nvn2.h、translator/ns2_shaders.py、Dsh.cs Nvn2Job）：控制段 0xe0 字节，魔数 0x98761234、版本 0xc9，+0x20 是哈希（这里填非零垃圾，不能当长度读），
//     +0x40 = 0x380（c1 起点）、+0x44 = 0x400（代码区长），+0x56 = 阶段字节（0 顶点 1 像素 2 几何 5 计算 6 任务 7 网格）；宿主阶段号 6 → 3、7 → 4（nvn2_stage_bits 同一映射）。
//     图形阶段代码区以 SPH 起头：字 0 = 类型 1 | 阶段字段 1 << 10 = 0x401；计算的代码区没有 SPH（字 0 = 0）；阶段字节 1 却没有 SPH 的按计算（5）。
//   NVN1（nvn_key.h、Dsh.cs JobFor）：控制段 0x880 字节，+0x20 = 0x880，+0x700 = 0x1f0、+0x704 = 0x200；代码区 78 56 34 12 起头，+0x30 字的 10..13 位：
//     1 顶点 → 0、5 像素 → 1、4 几何 → 2、2 外壳 → 3、3 域 → 4；老 GLSLC 顶点字 0x61（阶段位 0、低 5 位 1）→ 0；没有图形头 → 5。
// 反证（#2538）：同一份 NVN2 控制段按 NVN1 读（v2 = 0）——阶段 -1（控制段不到 0x708）、代码长读的是 +0x704（越过 0xe0 字节的控制段）
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nvn_ctl.h"
static unsigned checks;
#define CHECK(c) do { checks++; if (!(c)) { fprintf(stderr, "t_nvn_ctl:%d 失败：%s\n", __LINE__, #c); printf("✗ t_nvn_ctl：第 %d 行不通\n", __LINE__); exit(1); } } while (0)

static void put32(uint8_t *b, uint32_t at, uint32_t v) { memcpy(b + at, &v, 4); }

int main(void) {
    // ---- NVN2 ----
    static uint8_t c2[0x880];   // 控制段只有前 0xe0 字节有意义；缓冲开大，NVN1 读法的反证读 +0x704 不越界
    for (unsigned i = 0; i < 0xe0; i++) c2[i] = (uint8_t)(0xa5 ^ i);
    put32(c2, 0, 0x98761234u); put32(c2, 4, 0xc9);
    put32(c2, 0x40, 0x380); put32(c2, 0x44, 0x400);
    static uint8_t sph[0x400], nosph[0x400];
    put32(sph, 0, 0x401);   // 类型 1、阶段字段 1
    put32(nosph, 0, 0);
    struct { uint8_t byte; const uint8_t *code; int want; } n2[] = {
        {0, sph, 0}, {1, sph, 1}, {2, sph, 2}, {5, nosph, 5}, {6, sph, 3}, {7, sph, 4},
        {1, nosph, 5},          // 阶段字节 1、代码没有 SPH：计算
        {3, sph, 3}, {4, sph, 4},
        {8, sph, -1}, {0xff, sph, -1},
    };
    for (unsigned i = 0; i < sizeof n2 / sizeof *n2; i++) {
        c2[0x56] = n2[i].byte;
        int got = nvn_ctl_stage(c2, 0xe0, 1, n2[i].code, 0x400);
        if (got != n2[i].want) fprintf(stderr, "t_nvn_ctl: NVN2 阶段字节 %u 期望 %d 得 %d\n", n2[i].byte, n2[i].want, got);
        CHECK(got == n2[i].want);
    }
    c2[0x56] = 0;
    CHECK(nvn_ctl_stage(c2, 0x56, 1, sph, 0x400) == -1);   // 控制段不到 +0x56
    CHECK(nvn_ctl_stage(c2, 0xe0, 1, sph, 3) == -1);       // 代码区读不到 SPH 字
    CHECK(nvn_ctl_code_len(c2, 1) == 0x400);
    CHECK(nvn_ctl_min_len(1) == 0xd8);
    uint32_t a = 0, e = 0;
    CHECK(nvn_ctl_c1_need(1) == 0x48);
    nvn_ctl_c1(c2, 1, &a, &e); CHECK(a == 0x380 && e == 0x400);
    CHECK(nvn_ctl_v2_bytes(c2, 0xe0) == 1);
    CHECK(nvn_ctl_v2_bytes(c2, 0xd8) == 1);
    CHECK(nvn_ctl_v2_bytes(c2, 0xd7) == 0);    // 比最短的 NVN2 段还短
    CHECK(nvn_ctl_v2_bytes(c2, 0x760) == 0);   // NVN1 长度的段不认成 NVN2
    CHECK(nvn_ctl_v2_bytes(NULL, 0xe0) == 0);
    // 反证：按 NVN1 读同一份 NVN2 控制段
    put32(c2, 0x704, 0x4c4c);   // 控制段之外的字节
    CHECK(nvn_ctl_stage(c2, 0xe0, 0, sph, 0x400) == -1);
    CHECK(nvn_ctl_code_len(c2, 0) == 0x4c4c);

    // ---- NVN1 ----
    static uint8_t c1[0x880], code1[0x200];
    for (unsigned i = 0; i < sizeof c1; i++) c1[i] = (uint8_t)(i * 7 + 3);
    put32(c1, 0, 0x12345678u);   // NVN1 控制段开头不是 NVN2 魔数
    put32(c1, 0x20, 0x880); put32(c1, 0x700, 0x1f0); put32(c1, 0x704, 0x200);
    memcpy(code1, "\x78\x56\x34\x12", 4);
    struct { uint32_t w; int want; } n1[] = { {1u << 10, 0}, {5u << 10, 1}, {4u << 10, 2}, {2u << 10, 3}, {3u << 10, 4}, {0x61, 0}, {6u << 10, -1} };
    for (unsigned i = 0; i < sizeof n1 / sizeof *n1; i++) {
        put32(code1, 0x30, n1[i].w);
        int got = nvn_ctl_stage(c1, 0x880, 0, code1, 0x200);
        if (got != n1[i].want) fprintf(stderr, "t_nvn_ctl: NVN1 SPH 字 %#x 期望 %d 得 %d\n", n1[i].w, n1[i].want, got);
        CHECK(got == n1[i].want);
    }
    CHECK(nvn_ctl_stage(c1, 0x707, 0, code1, 0x200) == -1);   // 控制段不到 +0x704
    CHECK(nvn_ctl_stage(c1, 0x880, 0, code1, 0x33) == -1);    // 图形头还没到阶段字
    CHECK(nvn_ctl_stage(c1, 0x880, 0, nosph, 0x400) == 5);    // 没有图形头：计算
    CHECK(nvn_ctl_code_len(c1, 0) == 0x200);
    CHECK(nvn_ctl_min_len(0) == 0x760);
    CHECK(nvn_ctl_c1_need(0) == 0x708);
    nvn_ctl_c1(c1, 0, &a, &e); CHECK(a == 0x1f0 && e == 0x200);
    CHECK(nvn_ctl_v2_bytes(c1, 0x880) == 0);
    // NVN2 魔数 / 版本放进一份 NVN1 长度的段：按长度仍是 NVN1
    put32(c1, 0, 0x98761234u); put32(c1, 4, 0xc9);
    CHECK(nvn_ctl_v2_bytes(c1, 0x880) == 0);

    printf("✓ t_nvn_ctl：%u 项全过（NVN1 / NVN2 控制段：阶段、代码长、控制段下限、c1 段）\n", checks);
    return 0;
}
