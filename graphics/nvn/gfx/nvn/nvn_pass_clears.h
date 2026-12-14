// 开遍时哪些要清的附件得单开一遍清（rp_begin_ex_ → pass_clears；纯判定，Metal 的读写由调用方经回调给，单测 tests/pass_clears_test.sh）。
// Metal 把清除并进这一遍的载入动作，只清到这一遍覆盖的部分；NVN 清整张目标。两种情况要单开一遍先清、主遍改为载入：
//   layer_clears 步：不分层的遍里，要清的附件视图覆盖 ≥ 2 层（只清到挂上的那一层）；
//   size_clears 步：要清的附件比这一遍大（这一遍的渲染区域 = 最小附件，只清到那个角）。
// 原先两步各自把每个附件的描述符属性读一遍，size_clears 每遍还对每个附件求一次整份尺寸快照（父贴图链、内部分辨率登记、级数，只用到物理宽高）（#2303）。
//   这里先只看「挂上、要清、不是影子」的附件（候选）；没有候选就到此为止。分层步只对候选问层数；分层步拆走全部候选后不求尺寸；
//   求尺寸时每个附件只求一次，候选的比较复用同一份。判定与原先两步逐项相同（单测按原先两步的写法对随机 / 边界输入逐项比对）。
// 槽：颜色 0..nc-1，nc = 深度模板。附件号 k：颜色 0..nc-1，nc 深度，nc+1 模板；深度模板槽的附件是深度（挂了的话），否则模板。
#pragma once
#include <stdint.h>

enum { PC_MAXC = 8, PC_NATT = PC_MAXC + 2 };
typedef struct {
    int nc;                      // 颜色槽数（0..8）
    uint8_t tex[PC_NATT];        // 附件 k 挂了贴图
    uint8_t clr[PC_NATT];        // 附件 k 的载入动作是清除（没挂的不看）
    int layer_on;                // 跑分层步（遍不分层、层清除没关）
    void *ctx;
    int (*shadow)(void *ctx, int k);                                    // 附件 k 的贴图是影子（bcrt_is）
    unsigned long (*layers)(void *ctx, int k);                          // 附件 k 的视图从挂上的层起覆盖几层（att_layers）
    void (*extent)(void *ctx, int k, unsigned long *w, unsigned long *h);   // 附件 k 挂上那一级的物理宽高
    // 槽 slot（附件 k）单开一遍清：nl ≥ 2 = 分层步（清 nl 层）；nl = 0 = 尺寸步（附件 w x h，这一遍 pw x ph）
    void (*split)(void *ctx, int slot, int k, unsigned long nl, unsigned long w, unsigned long h, unsigned long pw, unsigned long ph);
} pc_pass;

static inline void pc_run(const pc_pass *p) {
    int nc = p->nc, dk = p->tex[nc] ? nc : nc + 1;
    unsigned cand = 0;
    for (int i = 0; i < nc; i++) if (p->tex[i] && p->clr[i] && !p->shadow(p->ctx, i)) cand |= 1u << i;
    if (p->tex[dk] && ((p->tex[nc] && p->clr[nc]) || (p->tex[nc + 1] && p->clr[nc + 1])) && !p->shadow(p->ctx, dk)) cand |= 1u << nc;
    if (!cand) return;
    if (p->layer_on)   // layer_clears 步：单开的那一遍清全部层，主遍改为载入，尺寸步不再看它
        for (int s = 0; s <= nc; s++) if (cand >> s & 1) {
            int k = s < nc ? s : dk; unsigned long nl = p->layers(p->ctx, k);
            if (nl >= 2) { p->split(p->ctx, s, k, nl, 0, 0, 0, 0); cand &= ~(1u << s); }
        }
    if (!cand) return;
    // size_clears 步：这一遍的渲染区域 = 挂上的附件（颜色、深度、模板）里最小的宽、最小的高；有候选就至少挂了一个，不会落到无附件遍的显式尺寸
    unsigned long w[PC_NATT], h[PC_NATT], pw = 0, ph = 0;
    for (int k = 0; k < nc + 2; k++) if (p->tex[k]) {
        p->extent(p->ctx, k, &w[k], &h[k]);
        pw = pw && pw < w[k] ? pw : w[k]; ph = ph && ph < h[k] ? ph : h[k];
    }
    for (int s = 0; s <= nc; s++) if (cand >> s & 1) {
        int k = s < nc ? s : dk;
        if (w[k] > pw || h[k] > ph) p->split(p->ctx, s, k, 0, w[k], h[k], pw, ph);
    }
}
