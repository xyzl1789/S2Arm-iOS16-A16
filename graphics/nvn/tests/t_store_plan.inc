// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// Included by t_nvn_replay.c。推迟定存储的判定规则（graphics/nvn/gfx/nvn/nvn_store_plan.h；后端 backend_vulkan.c ds_decide 照它定每个附件的存储与只读深度）。
// 按内容模型核，期望值不经被测函数：
//   一个附件的存储 M 与片上 T。一段物理通道 = 载入（LOAD：T = M，这是一次读；CLEAR：T = 清除值）→ 若干写（T = 新值）→ 存
//   （STORE：M = T；NONE：这一段没写则 M 不动、写过则 M = 毒；DONT_CARE：M = 毒）。毒 = 规范里「内容未定义」。
//   「真值」按逻辑顺序另记（每次写后真值 = 新值）；每次读（续开那段的 LOAD、逻辑通道之后的采样）读到的必须等于真值。
//   逻辑通道被切开（反馈快照 / 屏障 / 交段 / 二次同步）= 同一附件连着几段，后一段按 LOAD 续开。
// 负对照三个变异（任务单点名）：写过却判 NONE、之后会采样却判 DONT_CARE、切开续开时把前一段丢掉——跑同一组场景必须红。
// 只读深度：深度只读布局下这一段的深度写被丢（规范：只读布局里写深度未定义）；被直接采样时描述符里的布局与附件不符 = 错。
#include "nvn_store_plan.h"
typedef int (*stp_store_fn)(int base, int written, int none_ok, int no_read_after, int continues);
enum { STP_POISON = -1 };
struct stp_piece { int load_clear, nwrites; };
// 一个逻辑通道由 n 段组成；none_ok：设备有 STORE_OP_NONE；claim：给规则的「之后不读」证据；read_after：之后真有人读。全部读对回 1
static int stp_run(stp_store_fn f, int none_ok, const struct stp_piece *pc, int n, int claim, int read_after, int *last_op) {
    int M = 42, truth = 42, val = 100;
    for (int i = 0; i < n; i++) {
        int T;
        if (pc[i].load_clear) { T = 7; truth = 7; }
        else { T = M; if (T != truth) return 0; }   // 载入 = 读
        for (int k = 0; k < pc[i].nwrites; k++) { T = ++val; truth = T; }
        const int written = pc[i].load_clear || pc[i].nwrites > 0;
        const int op = f(NSP_STORE, written, none_ok, claim, i + 1 < n);
        if (last_op) *last_op = op;
        if (op == NSP_STORE) M = T;
        else if (op == NSP_NONE) { if (written) M = STP_POISON; }
        else M = STP_POISON;
    }
    return read_after ? M == truth : 1;
}
static int stp_mut_written_none(int base, int written, int none_ok, int no_read_after, int continues) {   // 写过也 NONE
    (void)written; if (base != NSP_STORE) return base; if (none_ok) return NSP_NONE; return no_read_after && !continues ? NSP_DONTCARE : NSP_STORE;
}
static int stp_mut_ignore_read(int base, int written, int none_ok, int no_read_after, int continues) {   // 不看「之后不读」的证据：写过就丢
    (void)no_read_after; if (base != NSP_STORE) return base; if (!written) return none_ok ? NSP_NONE : NSP_STORE; return !continues ? NSP_DONTCARE : NSP_STORE;
}
static int stp_mut_ignore_split(int base, int written, int none_ok, int no_read_after, int continues) {   // 不看是不是切开要续开
    (void)continues; if (base != NSP_STORE) return base; if (!written) return none_ok ? NSP_NONE : NSP_STORE; return no_read_after ? NSP_DONTCARE : NSP_STORE;
}
// 薄通道 a（nsp_skip_empty）：一段物理通道 = 载入方式 + 一串事件。可观察的结果 = 附件存储 M、遮挡查询读数 Q、存储缓冲 S。
//   照开：载入（LOAD：T = M；CLEAR：T = 7；DONT_CARE：T = 毒）→ 事件依次生效（画：T = 新值；查询：Q = 通过的样本数；存储写：S = 新值；
//   续接：后面这组目标又设了一次，之后的事件照样落在这一段里）→ 存回 M = T。整段不开：什么都不生效，M / Q / S 原样（Q 是「没读数」-1）。
//   期望 = 照开的结果（不经被测函数），规则说「不开」时两种做法结果必须一样。规则的输入按后端口径手算：written = 载入不是 LOAD 或画过；
//   work = 录过的会干活的调用数（画、查询、存储写都是，续接本身不录调用）。
// 负对照（任务单点名）：不看 work（通道里有遮挡查询 / 存储写照省）、不看 written（清除负载照省）、只数到续接之前（后续续接并进来的笔漏数）。
enum { SKE_DRAW = 1, SKE_QUERY, SKE_STORE, SKE_CONT };
struct ske_case { const char *name; int load; int ev[4]; int want_skip; };   // load：0 LOAD、1 CLEAR、2 DONT_CARE；ev 以 0 结尾
typedef int (*ske_rule)(int written, int work_all, int work_before_cont);
static int ske_real(int written, int work_all, int work_before_cont) { (void)work_before_cont; return nsp_skip_empty(1, written, work_all); }
static int ske_mut_nowork(int written, int work_all, int work_before_cont) { (void)work_all; (void)work_before_cont; return nsp_skip_empty(1, written, 0); }
static int ske_mut_nowritten(int written, int work_all, int work_before_cont) { (void)written; (void)work_before_cont; return nsp_skip_empty(1, 0, work_all); }
static int ske_mut_cont(int written, int work_all, int work_before_cont) { (void)work_all; return nsp_skip_empty(1, written, work_before_cont); }
// 跑一段：回 1 = 结果与照开一样；*skipped 给规则的判定
static int ske_run(ske_rule f, const struct ske_case *c, int *skipped) {
    int written = c->load != 0, work = 0, work_pre = 0, seen_cont = 0;
    for (int i = 0; i < 4 && c->ev[i]; i++) {
        if (c->ev[i] == SKE_CONT) { seen_cont = 1; continue; }
        work++; if (!seen_cont) work_pre++;
        if (c->ev[i] == SKE_DRAW) written = 1;
    }
    // 照开（参考）
    int M = 42, Q = -1, S = 5, T = c->load == 0 ? M : c->load == 1 ? 7 : STP_POISON, val = 100;
    for (int i = 0; i < 4 && c->ev[i]; i++) {
        if (c->ev[i] == SKE_DRAW) T = ++val;
        else if (c->ev[i] == SKE_QUERY) Q = 3;
        else if (c->ev[i] == SKE_STORE) S = 9;
    }
    M = T;
    const int skip = f(written, work, work_pre);
    if (skipped) *skipped = skip;
    if (!skip) return 1;
    return M == 42 && Q == -1 && S == 5;   // 不开：三样都保持开之前的值
}
static const struct ske_case g_ske_cases[] = {
    {"空通道（只 LOAD、什么都没录）", 0, {0}, 1},
    {"空通道、续接了同一组目标但后面没画", 0, {SKE_CONT, 0}, 1},
    {"清除负载、没画", 1, {0}, 0},
    {"DONT_CARE 载入、没画", 2, {0}, 0},
    {"通道里有遮挡查询", 0, {SKE_QUERY, 0}, 0},
    {"通道里有存储写（写掩码全零的绘制）", 0, {SKE_STORE, 0}, 0},
    {"后续续接把绘制并进来", 0, {SKE_CONT, SKE_DRAW, 0}, 0},
    {"后续续接把只写存储的绘制并进来", 0, {SKE_CONT, SKE_STORE, 0}, 0},
    {"一笔绘制", 0, {SKE_DRAW, 0}, 0},
};
static void t_skip_empty(void) {
    const int nc = (int)(sizeof g_ske_cases / sizeof *g_ske_cases);
    for (int i = 0; i < nc; i++) {
        int sk = -1; const int ok = ske_run(ske_real, &g_ske_cases[i], &sk);
        if (!ok || sk != g_ske_cases[i].want_skip) printf("skip empty 正控红：%s（结果一样 %d，判不开 %d，期望 %d）\n", g_ske_cases[i].name, ok, sk, g_ske_cases[i].want_skip);
        CHECK(ok && sk == g_ske_cases[i].want_skip);
    }
    CHECK(nsp_skip_empty(0, 0, 0) == 0);   // 开关关着一律照开
    static const struct { const char *name; ske_rule f; const char *must_fail; } muts[] = {
        {"不看录过的调用", ske_mut_nowork, "通道里有遮挡查询"},
        {"不看录过的调用（存储写）", ske_mut_nowork, "通道里有存储写（写掩码全零的绘制）"},
        {"不看清除负载", ske_mut_nowritten, "清除负载、没画"},
        {"只数到续接之前", ske_mut_cont, "后续续接把只写存储的绘制并进来"},
    };
    for (unsigned m = 0; m < sizeof muts / sizeof *muts; m++) {
        int red = 0, named = 0;
        for (int i = 0; i < nc; i++) if (!ske_run(muts[m].f, &g_ske_cases[i], NULL)) { red++; if (!strcmp(g_ske_cases[i].name, muts[m].must_fail)) named = 1; }
        printf("skip empty 负对照「%s」：%d / %d 个场景结果变了（点名场景%s）\n", muts[m].name, red, nc, named ? "红" : "没红");
        CHECK(red > 0 && named);
    }
}
// 场景表：全部场景用真规则都必须读对；每个变异至少一个场景读错（红）
struct stp_case { const char *name; int none_ok, claim, read_after, n; struct stp_piece pc[3]; int want_last; };
static const struct stp_case g_stp_cases[] = {
    {"没写、有 NONE、之后读",             1, 0, 1, 1, {{0, 0}}, NSP_NONE},
    {"没写、没有 NONE、之后读",           0, 0, 1, 1, {{0, 0}}, NSP_STORE},
    {"写过、之后采样",                    1, 0, 1, 1, {{0, 2}}, NSP_STORE},
    {"写过、没有 NONE、之后采样",         0, 0, 1, 1, {{0, 1}}, NSP_STORE},
    {"只清不画、之后读",                  1, 0, 1, 1, {{1, 0}}, NSP_STORE},
    {"切开：前段写、续开段没写、之后读",  1, 0, 1, 2, {{0, 1}, {0, 0}}, NSP_NONE},
    {"切开：证明之后不读，前段写、后段写", 1, 1, 0, 2, {{0, 1}, {0, 1}}, NSP_DONTCARE},
    {"切开三段：中段没写、证明之后不读",  1, 1, 0, 3, {{0, 2}, {0, 0}, {0, 1}}, NSP_DONTCARE},
    {"证明之后不读、写过",                1, 1, 0, 1, {{0, 1}}, NSP_DONTCARE},
};
static void t_store_plan(void) {
    int checks = g_checks, fails = g_fail;
    const int nc = (int)(sizeof g_stp_cases / sizeof *g_stp_cases);
    for (int i = 0; i < nc; i++) {   // 正控：真规则
        const struct stp_case *c = &g_stp_cases[i]; int last = -9;
        const int ok = stp_run(nsp_store, c->none_ok, c->pc, c->n, c->claim, c->read_after, &last);
        if (!ok || last != c->want_last) printf("store plan 正控红：%s（读对 %d，最后一段 %d，期望 %d）\n", c->name, ok, last, c->want_last);
        CHECK(ok && last == c->want_last);
    }
    // 负对照：同一组场景，变异规则至少有一个场景读错；并且错在点名的那个场景上
    static const struct { const char *name; stp_store_fn f; const char *must_fail; } muts[] = {
        {"写过却判 NONE", stp_mut_written_none, "写过、之后采样"},
        {"之后会采样却判 DONT_CARE", stp_mut_ignore_read, "写过、之后采样"},
        {"切开续开读到被丢的内容", stp_mut_ignore_split, "切开：证明之后不读，前段写、后段写"},
    };
    for (unsigned m = 0; m < sizeof muts / sizeof *muts; m++) {
        int red = 0, red_named = 0;
        for (int i = 0; i < nc; i++) {
            const struct stp_case *c = &g_stp_cases[i];
            if (!stp_run(muts[m].f, c->none_ok, c->pc, c->n, c->claim, c->read_after, NULL)) { red++; if (!strcmp(c->name, muts[m].must_fail)) red_named = 1; }
        }
        printf("store plan 负对照「%s」：%d / %d 个场景读错（点名场景%s）\n", muts[m].name, red, nc, red_named ? "红" : "没红");
        CHECK(red > 0 && red_named);
    }
    // 只读深度：真规则 vs 不看「这一段写过深度」/「被直接采样」的变异。模型：只读布局下这一段的深度写丢掉；被直接采样时布局不符算错
    struct { int written, dw_pipe, sampled; } rc[] = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {1, 1, 1}};
    int ro_real_bad = 0, ro_mut_w = 0, ro_mut_s = 0, ro_on_cnt = 0;
    for (unsigned i = 0; i < sizeof rc / sizeof *rc; i++) {
        const int want_ro = !rc[i].written && !rc[i].dw_pipe && !rc[i].sampled;   // 手算：只有三样都没有才可以只读
        const int real = nsp_ro_depth(1, rc[i].written, rc[i].dw_pipe, rc[i].sampled, 1);
        const int bad = real && (rc[i].written || rc[i].dw_pipe || rc[i].sampled);
        ro_real_bad += bad || real != want_ro; ro_on_cnt += real;
        const int mut_w = 1 && !rc[i].sampled;   // 变异：不看写
        ro_mut_w += mut_w && (rc[i].written || rc[i].dw_pipe);
        const int mut_s = !rc[i].written && !rc[i].dw_pipe;   // 变异：不看采样
        ro_mut_s += mut_s && rc[i].sampled;
    }
    CHECK(ro_real_bad == 0 && ro_on_cnt == 1);
    CHECK(nsp_ro_depth(0, 0, 0, 0, 1) == 0 && nsp_ro_depth(1, 0, 0, 0, 0) == 0);   // 开关关 / 反馈快照关（附件会被直接采样）都不只读
    CHECK(ro_mut_w > 0 && ro_mut_s > 0);
    printf("store plan 只读深度：真规则错 %d、只读 %d 例；负对照「不看写」错 %d 例、「不看采样」错 %d 例\n", ro_real_bad, ro_on_cnt, ro_mut_w, ro_mut_s);
    t_skip_empty();
    printf("t_store_plan: %d checks, %d failures\n", g_checks - checks, g_fail - fails);
}
