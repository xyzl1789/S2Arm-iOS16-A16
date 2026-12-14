// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// 开遍时哪些要清的附件单开一遍清（graphics/nvn/gfx/nvn/nvn_pass_clears.h 的 pc_run）与改前 nvn_mtl.m 的 layer_clears + size_clears 两步逐项相同（#2303）。
// 参照 ref_run 按改前两个函数逐句抄写，只把 Metal 描述符换成模型：附件 k 挂没挂、载入动作是不是清除、是不是影子、视图覆盖几层、挂上那一级的物理宽高；
//   无附件遍的显式尺寸也带上（改前 pass_dims 的兜底）。两边对同一输入各跑一次，比「单开一遍清」的事件序列（步、槽、附件、层数 / 尺寸、清深度 / 清模板）
//   和跑完后各附件的载入动作。输入：nc = 0 / 1 全枚举、nc = 2 方形尺寸全枚举、nc = 0..8 定种子随机。
// 另核开销承诺：没有候选（挂上、要清、不是影子）时不问层数、不求尺寸；分层步拆走全部候选后不求尺寸；求尺寸每个附件至多一次。
// 负对照：参照改坏四处（分层步拆走后不改载入、渲染区域只看要清的附件、深度模板槽取模板的尺寸、不看影子）各自必须比出差异，证明比对看得见这几种错。
#include "../gfx/nvn/nvn_pass_clears.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    int nc, layer_on;
    uint8_t tex[PC_NATT], clr[PC_NATT], shadow[PC_NATT];
    unsigned long layers[PC_NATT], w[PC_NATT], h[PC_NATT], bw, bh;   // bw / bh：无附件遍的显式尺寸
} model;
typedef struct { int kind, slot, k; unsigned long nl, w, h, pw, ph; int cd, cs; } ev;   // kind 1 分层步、2 尺寸步
typedef struct { ev e[2 * PC_NATT]; int n; unsigned q_shadow, q_layers, q_extent; } trace;

// 单开一遍清：与 nvn_mtl.m pc_split / 改前两函数相同——清深度 / 清模板按当时的载入动作，主遍对应附件改为载入
static void do_split(model *m, trace *t, int kind, int slot, int k, unsigned long nl, unsigned long w, unsigned long h, unsigned long pw, unsigned long ph) {
    int nc = m->nc, ds = slot == nc;
    int cd = ds && m->tex[nc] && m->clr[nc], cs = ds && m->tex[nc + 1] && m->clr[nc + 1];
    t->e[t->n++] = (ev){kind, slot, k, nl, w, h, pw, ph, cd, cs};
    if (!ds) m->clr[slot] = 0;
    else { if (cd) m->clr[nc] = 0; if (cs) m->clr[nc + 1] = 0; }
}

// ---- 参照：改前 layer_clears + size_clears（逐句对应；mut 为负对照的改坏方式）----
enum { MUT_NONE, MUT_LAYER_KEEPS_CLEAR, MUT_DIMS_CLEARED_ONLY, MUT_DS_STENCIL_EXTENT, MUT_NO_SHADOW };
static void ref_run(model *m, trace *t, int mut) {
    int n = m->nc;
    if (m->layer_on)
        for (int i = 0; i <= n && i <= 8; i++) {
            int ds = i == n || i == 8;
            int a = !ds ? i : m->tex[n] ? n : n + 1;
            int cd = ds && m->tex[n] && m->clr[n], cs = ds && m->tex[n + 1] && m->clr[n + 1];
            if (!m->tex[a] || (mut != MUT_NO_SHADOW && m->shadow[a]) || (ds ? !cd && !cs : !m->clr[a])) { if (ds) break; continue; }
            unsigned long nl = m->layers[a];
            if (nl < 2) { if (ds) break; continue; }
            if (mut == MUT_LAYER_KEEPS_CLEAR) { t->e[t->n++] = (ev){1, i, a, nl, 0, 0, 0, 0, cd, cs}; }
            else do_split(m, t, 1, i, a, nl, 0, 0, 0, 0);
            if (ds) break;
        }
    unsigned long pw = 0, ph = 0;   // pass_dims
    for (int k = 0; k < n + 2; k++) {
        if (!m->tex[k]) continue;
        if (mut == MUT_DIMS_CLEARED_ONLY && !m->clr[k]) continue;
        pw = pw ? (pw < m->w[k] ? pw : m->w[k]) : m->w[k]; ph = ph ? (ph < m->h[k] ? ph : m->h[k]) : m->h[k];
    }
    if (!pw) { pw = m->bw ? m->bw : 1; ph = m->bh ? m->bh : 1; }
    for (int i = 0; i <= n && i <= 8; i++) {
        int ds = i == n || i == 8;
        int a = !ds ? i : m->tex[n] ? n : n + 1;
        int cd = ds && m->tex[n] && m->clr[n], cs = ds && m->tex[n + 1] && m->clr[n + 1];
        if (!m->tex[a] || (mut != MUT_NO_SHADOW && m->shadow[a]) || (ds ? !cd && !cs : !m->clr[a])) { if (ds) break; continue; }
        int e = mut == MUT_DS_STENCIL_EXTENT && ds && m->tex[n + 1] ? n + 1 : a;
        if (m->w[e] <= pw && m->h[e] <= ph) { if (ds) break; continue; }
        do_split(m, t, 2, i, a, 0, m->w[e], m->h[e], pw, ph);
        if (ds) break;
    }
}

// ---- 被测：pc_run，回调读写同一个模型 ----
typedef struct { model *m; trace *t; } cx;
static int cb_shadow(void *c, int k) { cx *x = c; x->t->q_shadow++; return x->m->shadow[k]; }
static unsigned long cb_layers(void *c, int k) { cx *x = c; x->t->q_layers++; return x->m->layers[k]; }
static void cb_extent(void *c, int k, unsigned long *w, unsigned long *h) { cx *x = c; x->t->q_extent++; *w = x->m->w[k]; *h = x->m->h[k]; }
static void cb_split(void *c, int slot, int k, unsigned long nl, unsigned long w, unsigned long h, unsigned long pw, unsigned long ph) {
    cx *x = c; do_split(x->m, x->t, nl ? 1 : 2, slot, k, nl, w, h, pw, ph);
}
static void new_run(model *m, trace *t) {
    cx x = {m, t};
    pc_pass p = {.nc = m->nc, .layer_on = m->layer_on, .ctx = &x, .shadow = cb_shadow, .layers = cb_layers, .extent = cb_extent, .split = cb_split};
    memcpy(p.tex, m->tex, sizeof p.tex); memcpy(p.clr, m->clr, sizeof p.clr);
    pc_run(&p);
}

static unsigned long n_cases, n_split, n_layer_ev, n_size_ev, n_nocand, n_bad, n_cost_bad, mut_diff[5];
static int has_cand(const model *m) {
    int n = m->nc, dk = m->tex[n] ? n : n + 1;
    for (int i = 0; i < n; i++) if (m->tex[i] && m->clr[i] && !m->shadow[i]) return 1;
    return m->tex[dk] && ((m->tex[n] && m->clr[n]) || (m->tex[n + 1] && m->clr[n + 1])) && !m->shadow[dk];
}
static int same(const trace *a, const model *ma, const trace *b, const model *mb) {   // 逐字段比（结构里有填充字节，不整块 memcmp）
    if (a->n != b->n || memcmp(ma->clr, mb->clr, sizeof ma->clr)) return 0;
    for (int i = 0; i < a->n; i++) { const ev *x = &a->e[i], *y = &b->e[i];
        if (x->kind != y->kind || x->slot != y->slot || x->k != y->k || x->nl != y->nl || x->w != y->w || x->h != y->h || x->pw != y->pw || x->ph != y->ph || x->cd != y->cd || x->cs != y->cs) return 0; }
    return 1;
}
static void one(const model *m0) {
    model mr = *m0, mn = *m0; trace tr = {0}, tn = {0};
    ref_run(&mr, &tr, MUT_NONE); new_run(&mn, &tn);
    n_cases++;
    if (!same(&tr, &mr, &tn, &mn)) {
        if (n_bad++ < 5) { printf("✗ 不同：nc=%d layer_on=%d 参照 %d 次 / 新 %d 次\n", m0->nc, m0->layer_on, tr.n, tn.n); }
    }
    for (int i = 0; i < tr.n; i++) { n_split++; tr.e[i].kind == 1 ? n_layer_ev++ : n_size_ev++; }
    // 开销承诺
    int cand = has_cand(m0), natt = 0, layer_all = 1;
    for (int k = 0; k < m0->nc + 2; k++) natt += m0->tex[k];
    for (int i = 0; i < tn.n; i++) if (tn.e[i].kind != 1) layer_all = 0;
    if (!cand) n_nocand++;
    int bad = (!cand && (tn.q_layers || tn.q_extent || tn.n)) || tn.q_extent > (unsigned)natt || (!m0->layer_on && tn.q_layers);
    // 分层步拆走全部候选（全部事件都是分层步，且事件数 = 候选数）后不求尺寸
    int ncand = 0; { int n = m0->nc, dk = m0->tex[n] ? n : n + 1;
        for (int i = 0; i < n; i++) ncand += m0->tex[i] && m0->clr[i] && !m0->shadow[i];
        ncand += m0->tex[dk] && ((m0->tex[n] && m0->clr[n]) || (m0->tex[n + 1] && m0->clr[n + 1])) && !m0->shadow[dk]; }
    if (ncand && layer_all && tn.n == ncand && tn.q_extent) bad = 1;
    if (bad && n_cost_bad++ < 5) printf("✗ 开销：nc=%d 候选 %d 问层数 %u 次 求尺寸 %u 次（附件 %d）\n", m0->nc, cand, tn.q_layers, tn.q_extent, natt);
    // 负对照：改坏的参照与被测比
    for (int mu = 1; mu <= 4; mu++) { model mm = *m0; trace tm = {0}; ref_run(&mm, &tm, mu); mn = *m0; trace t2 = {0}; new_run(&mn, &t2); if (!same(&tm, &mm, &t2, &mn)) mut_diff[mu]++; }
}

static uint64_t rs = 0x2303c1ea5u;
static uint64_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }
static const unsigned long SZ[] = {1, 8, 32, 256, 720, 1280};
static const unsigned long LY[] = {1, 1, 1, 2, 6};

int main(int argc, char **argv) {
    int neg = argc > 1 && !strcmp(argv[1], "neg");
    // ① nc = 0 / 1：每个附件 挂 × 清 × 影子 × 层数{1,2} × 宽{8,32} × 高{8,32} 全枚举，分层步开 / 关
    for (int nc = 0; nc <= 1; nc++) {
        int na = nc + 2; unsigned long tot = 1; for (int k = 0; k < na; k++) tot *= 64;
        for (int lo = 0; lo <= 1; lo++) for (unsigned long c = 0; c < tot; c++) {
            model m = {.nc = nc, .layer_on = lo, .bw = 5, .bh = 7}; unsigned long v = c;
            for (int k = 0; k < na; k++, v /= 64) { unsigned b = (unsigned)(v % 64);
                m.tex[k] = b & 1; m.clr[k] = b >> 1 & 1; m.shadow[k] = b >> 2 & 1; m.layers[k] = b >> 3 & 1 ? 2 : 1; m.w[k] = b >> 4 & 1 ? 32 : 8; m.h[k] = b >> 5 & 1 ? 32 : 8; }
            one(&m);
        }
    }
    unsigned long c1 = n_cases;
    // ② nc = 2：方形（宽 = 高 ∈ {8,32}），每个附件 32 种全枚举
    for (int lo = 0; lo <= 1; lo++) for (unsigned long c = 0; c < 32ul * 32 * 32 * 32; c++) {
        model m = {.nc = 2, .layer_on = lo, .bw = 5, .bh = 7}; unsigned long v = c;
        for (int k = 0; k < 4; k++, v /= 32) { unsigned b = (unsigned)(v % 32);
            m.tex[k] = b & 1; m.clr[k] = b >> 1 & 1; m.shadow[k] = b >> 2 & 1; m.layers[k] = b >> 3 & 1 ? 6 : 1; m.w[k] = m.h[k] = b >> 4 & 1 ? 32 : 8; }
        one(&m);
    }
    unsigned long c2 = n_cases - c1;
    // ③ nc = 0..8 定种子随机：尺寸取自少数几档（常撞同尺寸），层数多为 1
    for (int it = 0; it < 400000; it++) {
        model m = {.nc = (int)(rnd() % 9), .layer_on = (int)(rnd() % 4 != 0), .bw = rnd() % 3, .bh = rnd() % 3};
        for (int k = 0; k < m.nc + 2; k++) {
            m.tex[k] = rnd() % 5 != 0; m.clr[k] = rnd() % 5 < 2; m.shadow[k] = rnd() % 10 == 0; m.layers[k] = LY[rnd() % 5];
            m.w[k] = SZ[rnd() % 6]; m.h[k] = rnd() % 3 ? m.w[k] : SZ[rnd() % 6];
        }
        one(&m);
    }
    unsigned long c3 = n_cases - c1 - c2;
    int fail = 0;
#define CHECK(c, ...) do { int ok_ = !!(c); fail |= !ok_; printf("%s ", ok_ ? "✓" : "✗"); printf(__VA_ARGS__); putchar('\n'); } while (0)
    if (!neg) {
        CHECK(n_bad == 0, "逐项相同：%lu / %lu 例不同（枚举 nc=0/1 %lu 例、nc=2 %lu 例、随机 %lu 例）", n_bad, n_cases, c1, c2, c3);
        CHECK(n_layer_ev > 0 && n_size_ev > 0 && n_nocand > 0, "射程：参照共单开 %lu 遍（分层步 %lu、尺寸步 %lu），无候选的 %lu 例", n_split, n_layer_ev, n_size_ev, n_nocand);
        CHECK(n_cost_bad == 0, "开销：无候选不问层数不求尺寸、分层步关时不问层数、拆完不求尺寸、求尺寸每附件至多一次（违反 %lu 例）", n_cost_bad);
    } else {   // 负对照（参数 neg，tests/nvn_pass_clears_test.sh 包在负对照标记里）：改坏的参照必须比出不同
        static const char *mn[] = {"", "分层步拆走后不改载入", "渲染区域只看要清的附件", "深度模板槽取模板的尺寸", "不看影子"};
        for (int mu = 1; mu <= 4; mu++) CHECK(mut_diff[mu] > 0, "「%s」：比出 %lu / %lu 例不同（期望 > 0）", mn[mu], mut_diff[mu], n_cases);
    }
    printf("%s t_pass_clears：%s\n", fail ? "✗" : "✓", fail ? "有不通" : "全部通过");
    return fail;
}
