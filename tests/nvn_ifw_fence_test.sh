#!/bin/bash
# 门禁覆盖：graphics/nvn/gfx/nvn/nvn_mtl.m graphics/nvn/gfx/nvn/nvn_snap.inc tests/nvn_ifw_fence_test.sh
# 在途内联常量更新表（ifw）查询的提前返回单测（#2303 ⑥，约 5 秒，不起 Metal、不开窗口）：bash tests/nvn_ifw_fence_test.sh
# 从 nvn_mtl.m 原样抽出 ifw 一段（enum IFW_N … gw_commit 之前）编成小程序，随机序列下逐项比三方：
#   真值 = 测试自己记的每笔成功写入（区间、栅栏）里「与查询相交且栅栏 > done」的最大栅栏（不经被测实现算出）；
#   参照 = 改前的三个查询函数原文（下面 ref_*，按页走桶链、不看外包）；被测 = 抽出来的现行 ifw_pending_fence / ifw_hits / ifw_get。
#   ① ifw_pending_fence == 真值 == 参照；ifw_hits == (真值 != 0) == 参照；ifw_get（≤ 64 KB，空覆盖表 / 预置一段覆盖两种）返回数、取出的表项、覆盖表、exact 与参照逐项相同
#   场景：A GPU 落后 0–2 次提交（常态）；B 落后 20–40 次（外包环 16 条装不下、挤进 spill）；C 一次提交塞满 6 万多块（ifw_put 拒收）；查询一半落在更新区、一半在别处（贴图 / 顶点那类大区间）
#   ② 外包不相交的查询（落在更新区外）一次桶头都不读；全程桶头读取 / 链上表项访问次数打出来（被测 vs 参照，只是本序列的计数，不是 CPU 时间）
#   ③ 倒回（nvn_snap.inc snap_seq_rewind）把外包环与 spill 一并清掉
#   ④ 负对照：抽出的代码分别改坏三处（不查 spill、同栅栏合并时不扩上界、链上取第一条重叠项时不看是否大于已有值而用更旧的项）→ 各自必须报红
set -u; H=$(cd "$(dirname "$0")/.." && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; bad=0
SRC="$H/graphics/nvn/gfx/nvn/nvn_mtl.m"
awk '/^enum \{ IFW_N = /{p=1} /^static void gw_commit\(/{p=0} p' "$SRC" > "$T/ifw_raw.c"
[ "$(grep -c 'static uint64_t ifw_pending_fence(uint64_t lo, uint64_t hi) {' "$T/ifw_raw.c")" = 1 ] && grep -q '^static int ifw_hits(' "$T/ifw_raw.c" && grep -q '^static int ifw_get(' "$T/ifw_raw.c" \
  || { echo "不通 抽取：nvn_mtl.m 里找不到 ifw 一段（enum IFW_N … gw_commit）"; exit 1; }
# 计数插桩（只换取址写法，语义不变）：桶头读取、链上表项访问
sed -e 's/g_ifw_head\[ifw_bucket(\([a-z]*\))\]/IFW_HEAD(ifw_bucket(\1))/g' -e 's/&g_ifw\[\([a-z]*\) % IFW_N\]/IFW_AT(\1)/g' "$T/ifw_raw.c" > "$T/ifw.c"
cat > "$T/h.c" <<'C'
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define MLOG(...) ((void)0)
static uint64_t g_done;
static uint64_t g_heads, g_visits;
#define IFW_HEAD(b) (g_heads++, g_ifw_head[b])
#define IFW_AT(s) (g_visits++, &g_ifw[(s) % IFW_N])
#include IFW_SRC
// ---- 参照：改前三个查询函数原文（计数同样插桩）----
static uint64_t ref_pending(uint64_t lo, uint64_t hi) {
    if (!g_ifw || hi <= lo) return 0;
    uint64_t done = g_done, f = 0;
    for (uint64_t pg = lo >> 12; pg <= (hi - 1) >> 12; pg++)
        for (uint64_t sq = IFW_HEAD(ifw_bucket(pg)); sq; ) {
            ifw_ent *x = IFW_AT(sq); if (x->seq != sq || x->fence <= done) break;
            if (x->lo < hi && lo < x->hi && x->fence > f) f = x->fence;
            sq = x->next; }
    return f;
}
static int ref_hits(uint64_t lo, uint64_t hi) {
    if (!g_ifw || hi <= lo) return 0;
    uint64_t done = g_done;
    for (uint64_t pg = lo >> 12; pg <= (hi - 1) >> 12; pg++)
        for (uint64_t s = IFW_HEAD(ifw_bucket(pg)); s; ) { ifw_ent *x = IFW_AT(s); if (x->seq != s || x->fence <= done) break; if (x->lo < hi && lo < x->hi) return 1; s = x->next; }
    return 0;
}
static int ref_get(uint64_t lo, uint64_t hi, uint64_t *cl, uint64_t *ch, int *nc, int *exact, ifw_ent **out) {
    if (!g_ifw) return 0;
    enum { NB = 18 };
    unsigned bk[NB]; uint64_t cur[NB]; int nb = 0, n = 0; uint64_t done = g_done;
    for (uint64_t pg = lo >> 12; pg <= (hi - 1) >> 12 && nb < NB; pg++) { unsigned b = ifw_bucket(pg); int k = 0; while (k < nb && bk[k] != b) k++; if (k == nb) { bk[nb] = b; cur[nb++] = g_ifw_head[b]; } }
    for (;;) {
        int bi = -1; for (int k = 0; k < nb; k++) { uint64_t s = cur[k]; if (!s) continue; ifw_ent *x = &g_ifw[s % IFW_N]; if (x->seq != s || x->fence <= done) { cur[k] = 0; continue; } if (bi < 0 || s > cur[bi]) bi = k; }
        if (bi < 0) return n;
        ifw_ent *x = &g_ifw[cur[bi] % IFW_N]; cur[bi] = x->next;
        if (!(x->lo < hi && lo < x->hi)) continue;
        uint64_t a = MAX(x->lo, lo), b = MIN(x->hi, hi);
        if (*exact && cov_has(cl, ch, *nc, a, b)) continue;
        if (n == IFW_HITS) return -1;
        out[n++] = x;
        if (*exact) { cov_add(cl, ch, nc, exact, a, b); if (*nc == 1 && cl[0] == lo && ch[0] == hi) return n; }
    }
}
// ---- 真值：每笔成功写入的区间与栅栏（只留还可能在途的）----
typedef struct { uint64_t lo, hi, fence; } wr;
static wr *g_tr; static size_t g_ntr, g_ctr;
static void tr_add(uint64_t lo, uint64_t hi, uint64_t f) { if (g_ntr == g_ctr) { g_ctr = g_ctr ? 2 * g_ctr : 4096; g_tr = realloc(g_tr, g_ctr * sizeof *g_tr); } g_tr[g_ntr++] = (wr){lo, hi, f}; }
static void tr_prune(void) { size_t k = 0; for (size_t i = 0; i < g_ntr; i++) if (g_tr[i].fence > g_done) g_tr[k++] = g_tr[i]; g_ntr = k; }
static uint64_t tr_pending(uint64_t lo, uint64_t hi) { uint64_t f = 0; for (size_t i = 0; i < g_ntr; i++) if (g_tr[i].fence > g_done && g_tr[i].lo < hi && lo < g_tr[i].hi && g_tr[i].fence > f) f = g_tr[i].fence; return f; }
static uint64_t rs = 0x9E3779B97F4A7C15ull;
static uint64_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }
static uint64_t rr(uint64_t n) { return n ? rnd() % n : 0; }
enum { HEAP = 0x40000000, HEAP_PAGES = 48 };
static uint64_t g_fence;   // 栅栏全程只增（同生产 nvn_be_sub_commit 的 ++g_fence）
static uint64_t nq, nq_hit, nq_far, far_heads, mism, nget, nget_hit, nrefused;
static uint64_t heads_new, heads_ref, visits_new, visits_ref;
static uint8_t src[2048];
static void query(uint64_t lo, uint64_t hi, int far) {
    uint64_t t = tr_pending(lo, hi);
    uint64_t h0 = g_heads, v0 = g_visits; uint64_t a = ifw_pending_fence(lo, hi); uint64_t hn = g_heads - h0; heads_new += hn; visits_new += g_visits - v0;
    h0 = g_heads; v0 = g_visits; uint64_t r = ref_pending(lo, hi); heads_ref += g_heads - h0; visits_ref += g_visits - v0;
    int hn2 = ifw_hits(lo, hi), hr = ref_hits(lo, hi);
    nq++; nq_hit += t != 0;
    if (far) { nq_far++; far_heads += hn; }
    if (a != t || r != t || hn2 != (t != 0) || hr != (t != 0)) { if (mism++ < 5) printf("  错 [%#llx,%#llx) 真值 %llu 被测 %llu 参照 %llu hits %d/%d done %llu\n", (unsigned long long)lo, (unsigned long long)hi, (unsigned long long)t, (unsigned long long)a, (unsigned long long)r, hn2, hr, (unsigned long long)g_done); }
    if (hi - lo <= 65536) {
        for (int pre = 0; pre < 2; pre++) {
            uint64_t cl1[COVN], ch1[COVN], cl2[COVN], ch2[COVN]; int nc1 = 0, nc2 = 0, ex1 = 1, ex2 = 1;
            if (pre) { uint64_t x = lo + rr(hi - lo), y = x + 1 + rr(hi - x); cl1[0] = cl2[0] = x; ch1[0] = ch2[0] = y; nc1 = nc2 = 1; }
            static ifw_ent *o1[IFW_HITS], *o2[IFW_HITS];
            int n1 = ifw_get(lo, hi, cl1, ch1, &nc1, &ex1, o1), n2 = ref_get(lo, hi, cl2, ch2, &nc2, &ex2, o2);
            int same = n1 == n2 && nc1 == nc2 && ex1 == ex2 && (n1 <= 0 || !memcmp(o1, o2, (size_t)n1 * sizeof *o1)) && !memcmp(cl1, cl2, (size_t)nc1 * 8) && !memcmp(ch1, ch2, (size_t)nc1 * 8);
            if (!pre && (n1 != 0) != (t != 0)) same = 0;   // 空覆盖表时：取到项 ⇔ 有在途且相交的写
            nget++; nget_hit += n1 != 0;
            if (!same && mism++ < 5) printf("  错 ifw_get [%#llx,%#llx) pre %d：被测 %d/%d/%d 参照 %d/%d/%d\n", (unsigned long long)lo, (unsigned long long)hi, pre, n1, nc1, ex1, n2, nc2, ex2);
        }
    }
}
static void run(const char *name, uint64_t seed, int commits, int minlag, int maxlag, int big_every) {
    rs = seed;
    for (int c = 0; c < commits; c++) {
        uint64_t fence = ++g_fence;
        int big = big_every && c % big_every == big_every - 1, k = big ? 4500 : 1 + (int)rr(40);   // 大提交：4500 笔 1 KB（每笔 16 块），一次超过表的 65536 格
        for (int i = 0; i < k; i++) {
            uint64_t len = big ? 1024 : rr(4) ? 4 + rr(252) : 256 + rr(769), lo = HEAP + (rr(HEAP_PAGES << 12) & ~15ull);
            for (uint64_t j = 0; j < len; j++) src[j] = (uint8_t)rnd();
            if (ifw_put(lo, lo + len, src, fence, g_done)) tr_add(lo, lo + len, fence); else nrefused++;
        }
        uint64_t lag = (uint64_t)minlag + rr((uint64_t)(maxlag - minlag) + 1); if (fence > lag && fence - lag > g_done) g_done = fence - lag;   // done 只增
        if (rr(8) == 0) tr_prune();
        for (int q = 0; q < 24; q++) {
            int far = q & 1; uint64_t lo, len;
            if (!far) { lo = HEAP - 4096 + rr((HEAP_PAGES + 2) << 12); len = 1 + (rr(3) ? rr(1024) : rr(70000)); }
            else { lo = (rr(2) ? 0x10000000 : HEAP + ((uint64_t)HEAP_PAGES << 12) + 8192) + rr(1 << 24); len = 1 + (rr(2) ? rr(4096) : rr(4 << 20)); }
            query(lo, lo + len, far);
        }
    }
    printf("  %s：提交 %d，查询累计 %llu（真值非 0 的 %llu），ifw_get %llu（取到项的 %llu），拒收累计 %llu\n", name, commits, (unsigned long long)nq, (unsigned long long)nq_hit, (unsigned long long)nget, (unsigned long long)nget_hit, (unsigned long long)nrefused);
}
int main(void) {
    run("A 落后 0–2 次", 0x1234567ull, 4000, 0, 2, 0);
    run("B 落后 20–40 次", 0xABCDEF1ull, 3000, 20, 40, 0);   // 在途提交多于外包环的 16 条：老外包进 spill
    run("C 大提交塞满表", 0x5555AAAull, 300, 0, 3, 40);
    printf("  桶头读取 被测 %llu / 参照 %llu；链上表项访问 被测 %llu / 参照 %llu；更新区外查询 %llu 次、桶头读取 %llu\n",
           (unsigned long long)heads_new, (unsigned long long)heads_ref, (unsigned long long)visits_new, (unsigned long long)visits_ref, (unsigned long long)nq_far, (unsigned long long)far_heads);
    int ok_range = nq_hit > 1000 && nq_hit < nq && nget_hit > 100 && nrefused > 0;   // 射程：命中 / 不命中 / 取到项 / 拒收都真走到
    printf("RESULT mism=%llu far_heads=%llu range=%d\n", (unsigned long long)mism, (unsigned long long)far_heads, ok_range);
    return mism || far_heads || !ok_range;
}
C
build() { clang -O1 -std=gnu11 -w -DIFW_SRC="\"$1\"" -o "$2" "$T/h.c" 2>"$2.err" || { echo "不通 编译 $1"; sed -n 1,10p "$2.err"; return 1; }; }
build "$T/ifw.c" "$T/t" || exit 1
"$T/t" > "$T/out.txt"; rc=$?; cat "$T/out.txt"
if [ $rc = 0 ]; then echo "通 ①② 被测 = 真值 = 参照（逐项），更新区外查询不读桶头"; else echo "不通 ①② rc=$rc"; bad=1; fi
# ③ 倒回清外包
if grep -q 'memset(g_ifw_head, 0, sizeof g_ifw_head);' "$H/graphics/nvn/gfx/nvn/nvn_snap.inc" && grep -q 'g_ifw_nfb = 0; g_ifw_spill = (ifw_fbox){0};' "$H/graphics/nvn/gfx/nvn/nvn_snap.inc"; then echo "通 ③ snap_seq_rewind 清桶头同时清外包环与 spill"
else echo "不通 ③ snap_seq_rewind 没清 g_ifw_nfb / g_ifw_spill"; bad=1; fi
# ④ 负对照：每种改坏都必须红
neg() {   # $1 名称 $2 sed 表达式（须真改到一处）
    sed -e "$2" "$T/ifw.c" > "$T/m.c"
    if cmp -s "$T/ifw.c" "$T/m.c"; then echo "不通 ④ $1：改坏表达式没改到代码（负对照失效）"; bad=1; return; fi
    build "$T/m.c" "$T/m" || { bad=1; return; }
    if "$T/m" > "$T/m.txt"; then echo "不通 ④ $1：改坏后仍绿（判据测不出）"; bad=1; else echo "通 ④ $1：改坏后红（$(grep RESULT "$T/m.txt")）"; fi
}
echo "【负对照开始】下面三个程序是故意改坏的抽取代码，按设计红"
neg "不查 spill" 's/if (g_ifw_spill.fence > done \&\&/if (0 \&\& g_ifw_spill.fence > done \&\&/'
neg "同栅栏合并不扩上界" 's/t->hi = MAX(t->hi, hi); return;/return;/'
neg "链上取第一条重叠项不比大小" 's/x->fence <= done || x->fence <= f) break;/x->fence <= done) break;/; s/if (x->lo < chi \&\& clo < x->hi) { f = x->fence; break; }/if (x->lo < chi \&\& clo < x->hi) f = x->fence;/'
echo "【负对照结束】"
[ $bad = 0 ] && echo "【绿】nvn_ifw_fence" || echo "【红】nvn_ifw_fence"
exit $bad
