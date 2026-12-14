// 排布记忆（nvn_tex.c memo_get，#2303 提交路径热点 ⑤）：记忆给出的排布与现算逐字段相同。
//   直接 #include nvn_tex.c，拿它的静态现算函数（layout_calc、不记录的 level_walk）当对照，与公开接口（走记忆）逐字段比：
//   ① 随机 + 边界描述（全部 target、全部格式号含未知、标志位组合、采样数、尺寸 0 / 1 / 奇数 / 大、级数 0–20、行距、打包排布），乱序反复查，
//     两张表各只有 LAY_SETS / LV_SETS 组 × MEMO_WAYS 路，覆盖 / 重算路径必然走到；按级查到 levels + 2 级（超出记忆级数的现走路径也走到）；
//   ② 键覆盖：对描述的每个字段，找两份只差这个字段、落在同一组（两张表都同组）、且现算结果不同的描述，先查一份再查另一份，结果必须是后一份自己的
//      （键漏了这个字段就会拿到前一份的）；每个字段都要找到这样一对，找不到算红（防判据空转）；
//   ③ memo_key_eq 对每个字段单独翻转都判不等。
// 用法：cc -std=c11 -I graphics/nvn/gfx/nvn t_nvn_tex_memo.c && ./a.out   退出 0 = 全过
#include "nvn_tex.c"
#include <stdio.h>
#include <stdlib.h>

static int bad;
#define CHECK(c, ...) do { if (!(c)) { if (bad < 20) { printf("✗ "); printf(__VA_ARGS__); printf("\n"); } bad++; } } while (0)

// 对照：改动前的公开接口算法，全部走现算
static int ref_linear(const nvn_texdesc *d) { return !fmt_of(d->format).bpb || (d->flags & (0x10 | 0x40)) || d->target == 10; }
static uint64_t ref_level(const nvn_texdesc *d, unsigned level, uint32_t *gobs) {
    fmt_t t = fmt_of(d->format); unsigned dpl; int layered; uint32_t w, h, z;
    shape(d, &dpl, &layered, &w, &h, &z);
    nvn_texlayout L; layout_calc(d, &L);
    return level_walk(d, level, dpl, w, h, z, L.tileH, L.tileD, t, gobs, 0, 0);
}
static void ref_tiles(const nvn_texdesc *d, unsigned level, unsigned *tileH, unsigned *tileD) {
    fmt_t t = fmt_of(d->format); unsigned dpl; int layered; uint32_t w, h, z;
    shape(d, &dpl, &layered, &w, &h, &z);
    uint32_t sx, sy; samples_xy(d->samples, &sx, &sy);
    nvn_texlayout L; layout_calc(d, &L);
    uint32_t lh = dpl >= 2 ? blk(mip(h * sy, level), t.bh) : 1, ld = dpl >= 3 ? mip(z, level) : 1;
    *tileH = adj_tile(L.tileH, 8, lh); *tileD = adj_tile(L.tileD, 1, ld);
}
static unsigned nq(const nvn_texdesc *d) { unsigned n = d->levels + 3; return n > 24 ? 24 : n; }   // 查到 levels + 2 级（mip 移位留在 32 以内）

// 记忆结果与现算结果逐字段比；返回不同的项数。what 非 NULL 时打出第一处不同
static int cmp_one(const nvn_texdesc *d, const char *what) {
    int n = 0;
    nvn_texlayout a, b; memset(&a, 0xa5, sizeof a); memset(&b, 0xa5, sizeof b);
    nvn_tex_layout(d, &a); layout_calc(d, &b);
    if (memcmp(&a, &b, sizeof a)) { n++; if (what) CHECK(0, "%s 排布不同 t%d f%#x fl%#x s%d %ux%ux%u lv%u st%u pkg%d：size %llu/%llu layer %llu/%llu align %u/%u layers %u/%u bpb %u/%u tile %u,%u/%u,%u",
        what, d->target, d->format, d->flags, d->samples, d->width, d->height, d->depth, d->levels, d->stride, d->pkg_layout,
        (unsigned long long)a.size, (unsigned long long)b.size, (unsigned long long)a.layer_size, (unsigned long long)b.layer_size, a.align, b.align, a.layers, b.layers, a.bpb, b.bpb, a.tileH, a.tileD, b.tileH, b.tileD); }
    for (unsigned l = 0; l < nq(d); l++) {
        uint64_t o = nvn_tex_level_offset(d, l), ro = 0; uint32_t g = nvn_tex_level_gobs(d, l), rg = 0;
        if (!ref_linear(d)) ro = ref_level(d, l, &rg);
        unsigned th, td, rth, rtd; nvn_tex_level_tiles(d, l, &th, &td); ref_tiles(d, l, &rth, &rtd);
        if (o != ro || g != rg || th != rth || td != rtd) { n++; if (what) CHECK(0, "%s 第 %u 级不同 t%d f%#x fl%#x %ux%ux%u lv%u：偏移 %llu/%llu GOB 列 %u/%u 块高深 %u,%u/%u,%u",
            what, l, d->target, d->format, d->flags, d->width, d->height, d->depth, d->levels, (unsigned long long)o, (unsigned long long)ro, g, rg, th, td, rth, rtd); }
    }
    return n;
}
// 现算结果是否不同（键覆盖用：两份描述的结果必须真不同，对照才有判别力）
static int ref_differs(const nvn_texdesc *a, const nvn_texdesc *b) {
    nvn_texlayout x, y; memset(&x, 0, sizeof x); memset(&y, 0, sizeof y); layout_calc(a, &x); layout_calc(b, &y);
    if (memcmp(&x, &y, sizeof x)) return 1;
    unsigned n = nq(a) < nq(b) ? nq(a) : nq(b);
    for (unsigned l = 0; l < n; l++) {
        uint32_t ga = 0, gb = 0; uint64_t oa = ref_linear(a) ? 0 : ref_level(a, l, &ga), ob = ref_linear(b) ? 0 : ref_level(b, l, &gb);
        if (oa != ob || ga != gb) return 1;
    }
    return 0;
}

static uint64_t rs = 0x2303f00dULL;
static uint32_t rnd(void) { rs = rs * 6364136223846793005ULL + 1442695040888963407ULL; return (uint32_t)(rs >> 33); }
static uint32_t pick(const uint32_t *v, unsigned n) { return v[rnd() % n]; }
static uint32_t dim(void) {
    static const uint32_t e[] = {0, 1, 2, 3, 7, 8, 9, 16, 17, 31, 64, 100, 112, 160, 255, 256, 288, 384, 512, 700, 720, 1024, 1232, 1280, 1920, 2048, 4096, 16384};
    return rnd() & 1 ? pick(e, sizeof e / sizeof *e) : 1 + rnd() % 2500;
}
static void rand_desc(nvn_texdesc *d) {
    static const uint32_t tg[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    static const uint32_t sm[] = {0, 1, 2, 4, 8, 16};
    static const uint32_t fb[] = {0x8, 0x10, 0x20, 0x40, 0x200, 0x1, 0x2, 0x4, 0x80, 0x100, 0x400};
    memset(d, 0, sizeof *d);
    d->target = (int)pick(tg, sizeof tg / sizeof *tg);
    d->format = (int)(rnd() % 8 ? rnd() % (NVN_FMT_MAX + 1) : NVN_FMT_MAX + 1 + rnd() % 8);   // 含未知格式号
    for (unsigned i = 0; i < sizeof fb / sizeof *fb; i++) if (rnd() % 4 == 0) d->flags |= (int)fb[i];
    d->samples = (int)pick(sm, sizeof sm / sizeof *sm);
    d->width = dim(); d->height = dim();
    d->depth = rnd() % 3 ? 1 + rnd() % 8 : dim() % 600;
    d->levels = rnd() % 5 ? rnd() % 13 : rnd() % 21;
    d->stride = rnd() % 3 ? 0 : rnd() % 20000;
    d->pkg_layout = rnd() % 3 ? 0 : (int)(rnd() % 0x1000) + 1;
}

int main(void) {
    // ① 随机 + 边界描述：先建一池，再乱序反复查（同一描述多次命中、不同描述挤同一槽）
    enum { POOL = 3000, QUERIES = 40000 };
    static nvn_texdesc pool[POOL];
    for (int i = 0; i < POOL; i++) rand_desc(&pool[i]);
    unsigned ncmp = 0, nlv_cases = 0, nlinear = 0, nsparse = 0, nmin = 0, npkg = 0, ndeep = 0;
    for (int i = 0; i < POOL; i++) {
        const nvn_texdesc *d = &pool[i];
        nlinear += ref_linear(d); nsparse += (d->flags & 0x20) != 0; nmin += (d->flags & 0x200) != 0; npkg += d->pkg_layout != 0; ndeep += d->levels + 1 >= MEMO_LV;
        cmp_one(d, "首查"); cmp_one(d, "复查"); ncmp += 2; nlv_cases += 2 * nq(d);
    }
    for (int q = 0; q < QUERIES; q++) { cmp_one(&pool[rnd() % POOL], "乱序"); ncmp++; }
    // 逐级倒着查（先查高级再查低级：一趟走完各级的记录也要对）
    for (int i = 0; i < 500; i++) {
        nvn_texdesc d; rand_desc(&d); d.target = 1; d.flags &= ~0x50; d.format = 0x25; d.levels = 1 + rnd() % 16;
        for (int l = (int)nq(&d) - 1; l >= 0; l--) {
            uint32_t g = 0, rg = 0; uint64_t o = nvn_tex_level_offset(&d, (unsigned)l), ro = ref_level(&d, (unsigned)l, &rg); g = nvn_tex_level_gobs(&d, (unsigned)l);
            CHECK(o == ro && g == rg, "倒查第 %d 级不同：偏移 %llu/%llu GOB 列 %u/%u", l, (unsigned long long)o, (unsigned long long)ro, g, rg);
        }
    }
    printf("① 随机 / 边界：%u 次逐项比（%u 个描述，其中线性 %u、稀疏标志 %u、MINIMAL_LAYOUT %u、打包排布 %u、级数超出记忆 %u）、按级比 %u+ 级\n",
           ncmp, POOL, nlinear, nsparse, nmin, npkg, ndeep, nlv_cases);

    // ② 键覆盖：每个字段找一对只差这个字段、同组、现算结果不同的描述
    static const char *fname[10] = {"target", "format", "flags", "samples", "width", "height", "depth", "levels", "stride", "pkg_layout"};
    int found[10] = {0};
    for (int f = 0; f < 10; f++) {
        for (int tries = 0; tries < 2000000 && found[f] < 3; tries++) {
            nvn_texdesc a, b; rand_desc(&a);
            if (f == 8) { a.flags |= 0x10; a.stride = rnd() % 20000; }   // 行距只在线性贴图上起作用
            b = a; uint32_t w[10]; memcpy(w, &b, sizeof w);
            w[f] ^= f == 7 ? 1 + rnd() % 15 : f == 8 || f == 4 || f == 5 ? 1 + rnd() % 64 : 1u << (rnd() % 10);   // 级数只改低 4 位（走级的移位留在 32 以内）
            memcpy(&b, w, sizeof w);
            if (memo_hash(&a) % LAY_SETS != memo_hash(&b) % LAY_SETS || !ref_differs(&a, &b)) continue;
            cmp_one(&a, "键覆盖·前"); int n = cmp_one(&b, NULL);
            CHECK(n == 0, "键覆盖：只差 %s 的两份描述同组，后查的那份拿到了不是自己的结果（%d 处不同）", fname[f], n);
            found[f]++;
        }
        CHECK(found[f] == 3, "键覆盖：字段 %s 找不到同组且结果不同的描述对（找到 %d 对）：判据空转", fname[f], found[f]);
    }
    printf("② 键覆盖：10 个字段各 %d/%d/%d/%d/%d/%d/%d/%d/%d/%d 对同组、结果不同的描述\n",
           found[0], found[1], found[2], found[3], found[4], found[5], found[6], found[7], found[8], found[9]);

    // ③ memo_key_eq 逐字段
    nvn_texdesc a; rand_desc(&a);
    CHECK(memo_key_eq(&a, &a), "memo_key_eq 同一描述判不等");
    for (int f = 0; f < 10; f++) {
        nvn_texdesc b = a; uint32_t w[10]; memcpy(w, &b, sizeof w); w[f] ^= 1; memcpy(&b, w, sizeof w);
        CHECK(!memo_key_eq(&a, &b), "memo_key_eq：只差 %s 判成相等", fname[f]);
    }
    printf("③ memo_key_eq：10 个字段逐个翻转\n");

    if (bad) { printf("✗ t_nvn_tex_memo：%d 处不对\n", bad); return 1; }
    printf("✓ t_nvn_tex_memo：全过\n");
    return 0;
}
