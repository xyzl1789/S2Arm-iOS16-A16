// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// NVN 高级混合（nvnBlendStateSetAdvancedMode，NV_blend_equation_advanced Rev 10）的片元变体（nvn_mtl.m 内含）。
//   包里的片元不带高级混合：所有片元多带公式只为极少数笔，不划算（出包几万个片元都多编一遍）。某个片元第一次被画在开了高级混合的附件上时，
//   取它在本机翻译出的普通版源码（兜底目录 <键>_b.metal，#674 可编程混合版：入口读目标、按 27 号槽的状态混合），插入这一种模式的公式，
//   出口改调 s2a_pblend_adv，存成 <键>_ab<模式>.metal 编出来（advb_build）。逐模式公式由 S2AAdvancedBlend.cs 生成（nvn_advblend_gen.inc，与鸿蒙端同一份）。
//   27 号槽（S2APBlend，gal_colorround.c k_pblend）每个附件的 (方程, 源系数, 目标系数) 的 .w：f[i][0].w = 模式，f[i][1].w = 位 0 源是预乘的、位 1–2 重叠
//   （0 UNCORRELATED / 1 DISJOINT / 2 CONJOINT），pso_pb_note 填。结果是预乘的 RGBA，直接写附件（这个附件的固定混合由宿主关掉，同 #674）
#include "nvn_advblend_gen.inc"

enum { ADVB_VERSION = 2, ADVB_FC = 118 };   // ADVB_VERSION：<键>_ab<模式>.metal 首行「// s2a:adv-blend <版本> <模式>」；ADVB_FC：变体的标记常量 s2a_pbadv_c 的编号（#674 开关是 110..117，gal_colorround.h GAL_PB_FC0）

// 普通版源码 → 这一种模式的变体源码（malloc；失败 NULL + why）。纯文本：t_nvn_pblend 直接拿它出变体
static char *advb_upgrade(const char *base, uint32_t mode, char *why, size_t n) {
    const char *gen = NULL; int kind = -1;
    for (size_t i = 0; i < sizeof k_advb_gen / sizeof k_advb_gen[0]; i++) if (k_advb_gen[i].mode == mode) { gen = k_advb_gen[i].msl; kind = k_advb_gen[i].kind; }
    if (!gen) { snprintf(why, n, "advanced blend mode %#x is not an NVN mode", mode); return NULL; }
    // 插在开关常量声明（gal_colorround.c：k_pblend 之后每个浮点输出一行 constant bool s2a_pb<n>_c …）的最后一行之后、入口之前
    const char *last = NULL;
    for (const char *q = strstr(base, "constant bool s2a_pb"); q; q = strstr(q + 1, "constant bool s2a_pb")) if (q == base || q[-1] == '\n') last = q;
    if (!last || !strstr(base, "struct S2APBlend")) { snprintf(why, n, "its source is not the programmable-blend version (no s2a_pb<n>_c switches)"); return NULL; }
    const char *at = strchr(last, '\n'); if (!at) { snprintf(why, n, "its source ends at the switch declarations"); return NULL; }
    at++;
    char head[160]; snprintf(head, sizeof head, "constant bool s2a_pbadv_c [[function_constant(%d)]]; constant bool s2a_pbadv_off = is_function_constant_defined(s2a_pbadv_c) && s2a_pbadv_c;\n", ADVB_FC);
    char tail[1800];
    if (kind == 2) snprintf(tail, sizeof tail,
        "static inline float4 s2a_adv(uint po, float4 s, float4 d) {\n"
        "    float As = s.w; bool pre = (po & 1u) != 0u;\n"
        "    return s2a_adv_x4(float4(pre ? s.xyz : s.xyz * As, As), d);\n"
        "}\n");
    else snprintf(tail, sizeof tail,
        "static inline float4 s2a_adv(uint po, float4 s, float4 d) {\n"
        "    float As = s.w, Ad = d.w; bool pre = (po & 1u) != 0u; uint ov = po >> 1;\n"
        "    float p0, p1, p2;\n"
        "    if (ov == 1u) { p0 = max(As + Ad - 1.0f, 0.0f); p1 = min(As, 1.0f - Ad); p2 = min(Ad, 1.0f - As); }\n"
        "    else if (ov == 2u) { p0 = min(As, Ad); p1 = max(As - Ad, 0.0f); p2 = max(Ad - As, 0.0f); }\n"
        "    else { p0 = As * Ad; p1 = As * (1.0f - Ad); p2 = Ad * (1.0f - As); }\n"
        "    float3 cs = pre ? (As <= 0.0f ? float3(0.0f) : s.xyz / As) : s.xyz;\n"
        "    float3 cd = Ad <= 0.0f ? float3(0.0f) : d.xyz / Ad;\n"
        "    float3 f = %s;\n"
        "    float3 w = %s;\n"
        "    return float4(f * p0 + w.y * cs * p1 + w.z * cd * p2, w.x * p0 + w.y * p1 + w.z * p2);\n"
        "}\n",
        kind == 1 ? "s2a_adv_hsl(cs, cd)" : "float3(s2a_adv_f(cs.x, cd.x), s2a_adv_f(cs.y, cd.y), s2a_adv_f(cs.z, cd.z))",
        kind == 1 ? "float3(1.0f)" : "s2a_adv_xyz()");
    char sel[400]; snprintf(sel, sizeof sel,
        "static inline float4 s2a_pblend_adv(float4 s, float4 d, float4 s1, float4 k, uint rgb_c, uint a_c) {\n"
        "    if (!s2a_pbadv_off && (rgb_c >> 24) == %uu) return s2a_adv(a_c >> 24, s, d);\n"
        "    return s2a_pblend(s, d, s1, k, rgb_c, a_c);\n"
        "}\n", mode);
    // 出口：gal_colorround.c 写的「if (s2a_pb<n>) <out>.<成员> = s2a_pblend(…)」改调 s2a_pblend_adv
    static const char call[] = "= s2a_pblend(", call2[] = "= s2a_pblend_adv(";
    size_t ncall = 0; for (const char *q = strstr(at, call); q; q = strstr(q + 1, call)) ncall++;
    if (!ncall) { snprintf(why, n, "its entry does not blend in the shader (no s2a_pblend call)"); return NULL; }
    size_t blen = strlen(base), add = strlen(head) + (kind == 1 ? strlen(k_advb_hsl) : 0) + strlen(gen) + strlen(tail) + strlen(sel) + ncall * (sizeof call2 - sizeof call);
    char *o = malloc(blen + add + 1); if (!o) { snprintf(why, n, "out of memory"); return NULL; }
    size_t k = (size_t)(at - base); memcpy(o, base, k);
    char *w = o + k;
    w = stpcpy(w, head); if (kind == 1) w = stpcpy(w, k_advb_hsl); w = stpcpy(w, gen); w = stpcpy(w, tail); w = stpcpy(w, sel);
    for (const char *p = at;;) {
        const char *q = strstr(p, call);
        if (!q) { w = stpcpy(w, p); break; }
        memcpy(w, p, (size_t)(q - p)); w += q - p; w = stpcpy(w, call2); p = q + sizeof call - 1;
    }
    return o;
}
