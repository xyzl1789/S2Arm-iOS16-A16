// nvn_vbuf_read_streams：bind_vbufs 只解析顶点着色器输入真取数的流（#618 诊断包：槽 5 绑着不在任何池的 336 字节地址，整局约 420 万次报「读零」）。
// 期望值全部手算自夹具（属性号 → 流号的对照表），不跑被测实现得来。
#include "../gfx/nvn/nvn_vbuf_read.h"
#include <stdio.h>

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("✗ "); } else printf("✓ "); printf(__VA_ARGS__); putchar('\n'); } while (0)

int main(void) {
    // 当前顶点属性状态：属性 0、1 在流 0，属性 2 在流 1，属性 3 在流 5，属性 4 在流 5 但格式 0，属性 5 流号 20（越界）
    const uint8_t st[6] = {0, 0, 1, 5, 5, 20}, fm[6] = {0x2c, 0x2c, 0x10, 0x2c, 0, 0x2c};
    uint32_t m;

    // ① #618 的形状：着色器只读属性 0 / 1 / 2，流 5 虽绑着地址但没有输入引用它 → 只有流 0、1
    const uint8_t r012[3] = {0, 1, 2};
    m = nvn_vbuf_read_streams(r012, 3, st, fm, 6);
    CHECK(m == 0x3, "只读属性 0/1/2：取数的流 = {0,1}（实得 %#x），流 5 不解析、不报读零", m);

    // ② 着色器读属性 3 → 流 5 也要解析（真读零时照旧报红）
    const uint8_t r23[2] = {2, 3};
    m = nvn_vbuf_read_streams(r23, 2, st, fm, 6);
    CHECK(m == ((1u << 1) | (1u << 5)), "读属性 2/3：流 = {1,5}（实得 %#x）", m);

    // ③ 格式 0 的属性不取数（pso_desc 让它读零缓冲），越界流号不算
    const uint8_t r45[2] = {4, 5};
    m = nvn_vbuf_read_streams(r45, 2, st, fm, 6);
    CHECK(m == 0, "属性 4（格式 0）/ 5（流号 20）：不取任何流（实得 %#x）", m);

    // ④ 属性号 ≥ 当前绑的属性个数：pso_key_fill 不拷它，不取数
    m = nvn_vbuf_read_streams(r23, 2, st, fm, 3);
    CHECK(m == (1u << 1), "只绑 3 个属性时读属性 2/3：流 = {1}（实得 %#x）", m);

    // ⑤ 属性号 ≥ 16 与没有输入的着色器
    const uint8_t r_big[2] = {16, 200};
    m = nvn_vbuf_read_streams(r_big, 2, st, fm, 6);
    CHECK(m == 0, "属性号 16 / 200：不算（实得 %#x）", m);
    m = nvn_vbuf_read_streams(r012, 0, st, fm, 6);
    CHECK(m == 0, "没有顶点输入：不解析任何槽（实得 %#x）", m);

    // ⑥ 顶点布局缓存 nvn_vlayout（#2303）：手算夹具。属性 0 流 0 偏移 0 宽 12、属性 1 流 0 偏移 12 宽 8、属性 2 流 1 偏移 4 宽 4、
    //   属性 3 流 5 偏移 0 宽 16、属性 4 流 5 偏移 20 宽 4 且格式 0（不取数，但末端照算）、属性 5 流号 20（越界，不算）
    {
        const uint32_t off[6] = {0, 12, 4, 0, 20, 0}; const uint8_t es[6] = {12, 8, 4, 16, 4, 4};
        nvn_vlayout L; nvn_vlayout_build(&L, st, fm, off, es, 6);
        CHECK(L.reach[0] == 20 && L.reach[1] == 8 && L.reach[5] == 24 && L.reach[2] == 0, "流末端：流 0 = 20、流 1 = 8、流 5 = 24（含格式 0 的属性）、空流 = 0（实得 %u/%u/%u/%u）", L.reach[0], L.reach[1], L.reach[5], L.reach[2]);
        CHECK(nvn_vlayout_ext(&L, 0, 16) == 20 && nvn_vlayout_ext(&L, 0, 32) == 32 && nvn_vlayout_ext(&L, 2, 12) == 12, "ext = max(步长, 末端)：20 / 32 / 12（实得 %llu/%llu/%llu）",
              (unsigned long long)nvn_vlayout_ext(&L, 0, 16), (unsigned long long)nvn_vlayout_ext(&L, 0, 32), (unsigned long long)nvn_vlayout_ext(&L, 2, 12));
        CHECK(nvn_vlayout_want(&L, r012, 3) == 0x3 && nvn_vlayout_want(&L, r45, 2) == 0 && nvn_vlayout_want(&L, r_big, 2) == 0, "取数流与 ①③⑤ 同（实得 %#x/%#x/%#x）",
              nvn_vlayout_want(&L, r012, 3), nvn_vlayout_want(&L, r45, 2), nvn_vlayout_want(&L, r_big, 2));
        nvn_vlayout_build(&L, st, fm, off, es, 3);
        CHECK(nvn_vlayout_want(&L, r23, 2) == (1u << 1) && L.reach[5] == 0, "只绑 3 个属性：取数流 {1}、流 5 末端 0（实得 %#x / %u）", nvn_vlayout_want(&L, r23, 2), L.reach[5]);
    }

    // ⑦ 与改前逐笔算法逐项相等（随机布局 20 万组，含边界：nattr 0..20、流号 0..31、格式 0、偏移 19 位上限、宽 1..16、读的属性号 0..255）。
    //   参照 = 改前 bind_vbufs 的写法原样搬来：每个流扫全部属性求「偏移 + 宽」最大再与步长取大；取数流 = nvn_vbuf_read_streams。
    //   覆盖面自检：两种写错的末端算法（漏掉格式 0 的属性 / 属性个数多算一个）在这组随机布局上必须与参照有差别，否则随机数没覆盖到这两种情形、上面的 0 不符不说明问题
    //   （改坏 nvn_vbuf_read.h 的变异核对：漏格式 0 / ext 不与步长取大 / 取数位不判格式 0 三种各红两项，属性个数多算一个越界即崩）
    {
        uint64_t seed = 0x2303;
        #define RND() (seed = seed * 6364136223846793005ull + 1442695040888963407ull, (uint32_t)(seed >> 33))
        long bad = 0, mut_fmt0 = 0, mut_na = 0, rounds = 200000;
        for (long it = 0; it < rounds; it++) {
            uint8_t ast[16], afm[16], aes[16], an[40]; uint32_t aoff[16];
            int nattr = (int)(RND() % 21), nv = (int)(RND() % 40);
            for (int a = 0; a < 16; a++) {
                ast[a] = (uint8_t)(RND() % 4 == 0 ? RND() % 32 : RND() % 4);   // 多数落在 0..3，让同一流上常有几个属性
                afm[a] = (uint8_t)(RND() % 5 == 0 ? 0 : 1 + RND() % 255);
                aoff[a] = RND() % 8 == 0 ? (1u << 19) - 1 - RND() % 4 : RND() % 64;
                aes[a] = (uint8_t)(1 + RND() % 16);
            }
            for (int v = 0; v < nv; v++) an[v] = (uint8_t)(RND() % 6 == 0 ? RND() % 256 : RND() % 18);
            nvn_vlayout L; nvn_vlayout_build(&L, ast, afm, aoff, aes, nattr);
            int na = nattr < 16 ? nattr : 16;
            if (nvn_vlayout_want(&L, an, nv) != nvn_vbuf_read_streams(an, nv, ast, afm, na)) bad++;
            for (int s = 0; s < 16; s++) {
                uint32_t stride = RND() % 3 == 0 ? 0 : RND() % 80;
                uint64_t ref = stride, ref_m1 = stride, ref_m2 = stride;
                for (int a = 0; a < nattr && a < 16; a++) if (ast[a] == s) { uint64_t e = aoff[a] + (uint64_t)aes[a]; if (e > ref) ref = e; if (afm[a] && e > ref_m1) ref_m1 = e; }
                for (int a = 0; a < nattr + 1 && a < 16; a++) if (ast[a] == s) { uint64_t e = aoff[a] + (uint64_t)aes[a]; if (e > ref_m2) ref_m2 = e; }
                uint64_t got = nvn_vlayout_ext(&L, s, stride);
                if (got != ref) bad++;
                if (ref_m1 != ref) mut_fmt0++;   // 写错的建表（漏格式 0）在这一格会给出 ref_m1，与参照不同 = 被抓出
                if (ref_m2 != ref) mut_na++;
            }
        }
        CHECK(bad == 0, "随机布局 %ld 组 × 16 流：新建表的 ext / 取数流与改前算法不符 %ld 处", rounds, bad);
        CHECK(mut_fmt0 > 0 && mut_na > 0, "覆盖面：漏算格式 0 属性的写法在 %ld 格与参照不同、属性个数多算一个的写法在 %ld 格不同（都须 > 0）", mut_fmt0, mut_na);
        #undef RND
    }

    printf("%s t_vbuf_read：%d 项，%d 处不符\n", fails ? "✗" : "✓", checks, fails);
    return fails != 0;
}
