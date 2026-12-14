// 纹理子分配的反例（宿主，纯逻辑）：块归属、对齐、切分余量、区间不重叠。
#include <stdio.h>
#include <string.h>
#include "nvn_vk_tex_suballoc.h"

static int fails;
static void check(int cond, const char *what) {
    printf("  %s %s\n", cond ? "ok  " : "FAIL", what);
    if (!cond) fails++;
}

int main(void) {
    struct s2a_sub_allocator a;
    uint64_t off_a = 0, off_b = 0, off_b2 = 0;

    printf("== 纹理子分配 ==\n");
    s2a_sub_init(&a);
    int A = s2a_sub_add_block(&a, /*type*/ 1, 4096, /*owner*/ 100);
    int B = s2a_sub_add_block(&a, /*type*/ 1, 4096, /*owner*/ 200);
    check(A >= 0 && B >= 0 && A != B, "两个块各自登记");

    // 1) 基本分配
    check(s2a_sub_alloc_in(&a, A, 256, 256, &off_a) == 0 && off_a % 256 == 0, "A 块 256B/256 对齐");
    check(s2a_sub_alloc_in(&a, B, 512, 512, &off_b) == 0 && off_b % 512 == 0, "B 块 512B/512 对齐");

    // 2) 释放 B 的区间后，再从 B 分配必须回到 B（不能串到 A）
    s2a_sub_free(&a, B, off_b, 512);
    check(s2a_sub_alloc_in(&a, B, 512, 512, &off_b2) == 0, "从 B 重新分配成功");
    check(off_b2 == off_b, "重新分配回到 B 的同一段");

    // 3) 对齐：空闲区间起点只 256 对齐时，请求 512 必须重对齐（旧的空测释放偏移 0，本就 512 对齐，
    //    把 s2a_sub_alloc_in 里的 s2a_sub_align_up 去掉照样绿，维护方 11-04 复审判为空测）。
    {
        struct s2a_sub_allocator al;
        s2a_sub_init(&al);
        int A2 = s2a_sub_add_block(&al, 1, 4096, 100);
        uint64_t s1 = 0, s2 = 0, x = 0;
        check(s2a_sub_alloc_in(&al, A2, 256, 256, &s1) == 0 && s1 == 0, "对齐用例：A 第一段 256B/256（偏移 0）");
        check(s2a_sub_alloc_in(&al, A2, 256, 256, &s2) == 0 && s2 == 256, "对齐用例：A 第二段 256B/256（偏移 256）");
        s2a_sub_free(&al, A2, s2, 256);                  // 空闲区间起点 256：只 256 对齐
        check(s2a_sub_alloc_in(&al, A2, 128, 512, &x) == 0, "对齐用例：A 内 512 对齐分配成功");
        check(x % 512 == 0, "对齐用例：返回偏移满足 512 对齐（空闲起点 256，必须重对齐）");
    }

    // 4) 切分余量仍可再分配，且不重叠
    {
        uint64_t p = 0, q = 0;
        struct s2a_sub_allocator b2;
        s2a_sub_init(&b2);
        int C = s2a_sub_add_block(&b2, 2, 8192, 300);
        check(s2a_sub_alloc_in(&b2, C, 1024, 64, &p) == 0, "C 块首个 1024B");
        check(s2a_sub_alloc_in(&b2, C, 1024, 64, &q) == 0, "C 块第二个 1024B（bump 区）");
        check(p + 1024 <= q, "两块区间不重叠");
        s2a_sub_free(&b2, C, p, 1024);                   // 归还首段
        uint64_t r = 0;
        check(s2a_sub_alloc_in(&b2, C, 1024, 64, &r) == 0, "归还后能再切");
        check(r == p, "复用归还的那一段");
    }

    // 5) 跨块不串：B 的空闲区间不能被 A 的请求命中
    {
        struct s2a_sub_allocator c;
        s2a_sub_init(&c);
        int X = s2a_sub_add_block(&c, 3, 2048, 1);
        int Y = s2a_sub_add_block(&c, 3, 2048, 2);
        uint64_t oy = 0, ox = 0, oy2 = 0;
        check(s2a_sub_alloc_in(&c, Y, 512, 512, &oy) == 0, "Y 块分配一段");
        s2a_sub_free(&c, Y, oy, 512);                       // Y 空闲表出现一段
        check(s2a_sub_alloc_in(&c, X, 512, 512, &ox) == 0, "X 块分配（走自己的 bump 区）");
        // 真正的判据：向 Y 再要一次，必须还能拿到刚才归还的那一段 —— 说明 X 的分配没吃掉 Y 的空闲区间。
        check(s2a_sub_alloc_in(&c, Y, 512, 512, &oy2) == 0 && oy2 == oy,
              "X 的分配没有吃掉 Y 的空闲区间（跨块不串）");
    }

    // 6) 块满时失败而不是越界
    {
        struct s2a_sub_allocator d;
        s2a_sub_init(&d);
        int D = s2a_sub_add_block(&d, 4, 1024, 9);
        uint64_t o = 0;
        check(s2a_sub_alloc_in(&d, D, 1024, 1, &o) == 0, "刚好占满");
        check(s2a_sub_alloc_in(&d, D, 1, 1, &o) != 0, "再要就失败（不越界）");
    }
    // 7) 三段双向合并 + 尾部回缩到 used == 0
    {
        struct s2a_sub_allocator m;
        s2a_sub_init(&m);
        int M = s2a_sub_add_block(&m, 1, 4096, 7);
        uint64_t o0 = 0, o1 = 0, o2 = 0, o3 = 0, big = 0;
        check(s2a_sub_alloc_in(&m, M, 1024, 64, &o0) == 0 &&
              s2a_sub_alloc_in(&m, M, 1024, 64, &o1) == 0 &&
              s2a_sub_alloc_in(&m, M, 1024, 64, &o2) == 0 &&
              s2a_sub_alloc_in(&m, M, 1024, 64, &o3) == 0, "连续分配 4 段");
        s2a_sub_free(&m, M, o0, 1024);
        s2a_sub_free(&m, M, o2, 1024);
        s2a_sub_free(&m, M, o1, 1024); // 左右同时合并成 [0, 3072)
        check(s2a_sub_alloc_in(&m, M, 3072, 64, &big) == 0 && big == 0, "双向合并后可分配整段 3072B");
        s2a_sub_free(&m, M, o3, 1024);
        s2a_sub_free(&m, M, big, 3072);
        check(m.blocks[M].used == 0 && m.free_n == 0, "全释放后 bump 高水位回缩到 0 且无碎片");
    }

    // 8) reset_block 与 remove_block 清理空闲表并复用槽位
    {
        struct s2a_sub_allocator r;
        s2a_sub_init(&r);
        int B0 = s2a_sub_add_block(&r, 1, 4096, 1);
        int B1 = s2a_sub_add_block(&r, 1, 4096, 2);
        uint64_t p0 = 0, p1 = 0, q0 = 0, q1 = 0;
        s2a_sub_alloc_in(&r, B0, 512, 64, &p0);
        s2a_sub_alloc_in(&r, B0, 512, 64, &p1);
        s2a_sub_alloc_in(&r, B1, 512, 64, &q0);
        s2a_sub_alloc_in(&r, B1, 512, 64, &q1);
        s2a_sub_free(&r, B0, p0, 512);
        s2a_sub_free(&r, B1, q0, 512);
        s2a_sub_reset_block(&r, B0);
        check(r.blocks[B0].used == 0 && r.free_n == 1 && r.free_list[0].block == B1, "reset 只清目标块");
        s2a_sub_remove_block(&r, B0);
        check(!r.blocks[B0].live && r.free_n == 1 && r.free_list[0].block == B1, "remove 不伤其他块");
        int B2 = s2a_sub_add_block(&r, 2, 8192, 3);
        check(B2 == B0 && r.blocks[B2].type == 2 && r.blocks[B2].size == 8192, "复用已注销块槽位");
    }

    // 9) 随机压力反例：20,000 次分配/释放，严检 I1 不重叠 + I2 对齐 + I3 块归属
    {
        struct s2a_sub_allocator s;
        s2a_sub_init(&s);
        enum { NB = 6, MAX_LIVE = 256 };
        int blks[NB];
        for (int i = 0; i < NB; i++) blks[i] = s2a_sub_add_block(&s, (uint32_t)(i & 1), 16ull << 20, i);
        struct sub_live { int blk; uint64_t off, sz; } live[MAX_LIVE];
        int nlive = 0;
        uint64_t rng = 0x9e3779b97f4a7c15ull;
        int ok_inv = 1;
        for (int step = 0; step < 20000 && ok_inv; step++) {
            rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
            if (nlive > 0 && (nlive == MAX_LIVE || (rng & 3) == 0)) {
                int idx = (int)(rng % (uint64_t)nlive);
                s2a_sub_free(&s, live[idx].blk, live[idx].off, live[idx].sz);
                live[idx] = live[--nlive];
            } else {
                int b = blks[rng % NB];
                uint64_t align = 16ull << ((rng >> 8) % 13);   // 16B .. 64KB
                uint64_t sz = ((rng >> 16) % 262144) + 16;     // 16B .. 256KB
                uint64_t off = 0;
                if (s2a_sub_alloc_in(&s, b, sz, align, &off) == 0) {
                    if (off % align != 0 || off + sz > s.blocks[b].size) { ok_inv = 0; break; }
                    for (int k = 0; k < nlive; k++) {
                        if (live[k].blk != b) continue;
                        if (!(off + sz <= live[k].off || live[k].off + live[k].sz <= off)) {
                            ok_inv = 0; break;
                        }
                    }
                    live[nlive++] = (struct sub_live){ b, off, sz };
                }
            }
        }
        while (nlive > 0) {
            nlive--;
            s2a_sub_free(&s, live[nlive].blk, live[nlive].off, live[nlive].sz);
        }
        int all_empty = 1;
        for (int i = 0; i < NB; i++) if (s.blocks[blks[i]].used != 0) all_empty = 0;
        check(ok_inv, "随机 20,000 次压力：不变量 I1(不重叠)/I2(对齐)/I3(块归属) 全成立");
        check(all_empty && s.free_n == 0, "随机压力全释放后所有块回缩至 0、零泄露");
    }

    printf("%s\n", fails ? "nvn-vk-tex-suballoc: 失败" : "nvn-vk-tex-suballoc: 通过");
    return fails ? 1 : 0;
}
