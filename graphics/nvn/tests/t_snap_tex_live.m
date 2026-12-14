// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// 快照恢复建贴图前判内存池还在不在（D-S68N：iPhone 0.6.9 恢复时 tex_mtl → tex_rd_size 读 t->pool->mem，池对象所在页已不可访问，两局同址 SIGBUS）。
//   含生产 nvn_mtl.m 源码（同 t_res_site.m 写法）。期望按语义手写：
//   ① 池对象在一页 PROT_NONE 上：判不活、不崩（原先直接读它的 magic / mem 就是 SIGBUS）；② 池对象可读但 magic 已被收尾清成 0：不活；
//   ③ 池对象可读、magic = POOL：活；④ 不在池里的贴图（pool 为空）：照旧交给 tex_mtl（活）。不活的计数 = 2
//   ⑤ 恢复末尾清登记：两张挂死池（不可访问页）、一张挂已收尾的池、一张活池、一张没有池、一张早已标释放 → 死池 2 个、受影响登记 3 张；
//     三张标成已释放（池表遍历 tex_storage_live 判 0、不读池对象），活池与没有池的不动；⑥ 首用预传的候选副本还挂死池：tp_storage_ok 判 0、不崩
//     负对照（子进程，不清登记直接遍历）：tex_storage_live 读不可访问的池 → 收到信号
#ifndef SNAP_TEX_LIVE_SOURCE
#define SNAP_TEX_LIVE_SOURCE "../gfx/nvn/nvn_mtl.m"
#endif
#include SNAP_TEX_LIVE_SOURCE
#include <sys/mman.h>
#include <sys/wait.h>

static unsigned checks, failures;
#define CHECK(c, ...) do { checks++; int ok=!!(c); failures+=!ok; printf("%s ",ok?"PASS":"FAIL"); printf(__VA_ARGS__); putchar('\n'); fflush(stdout); } while(0)

int main(void) { @autoreleasepool {
    size_t pg = (size_t)getpagesize();
    uint8_t *page = mmap(NULL, 2 * pg, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    if (page == MAP_FAILED) { printf("FAIL mmap\n"); return 1; }
    pool_t *dead = (pool_t *)page, *live = (pool_t *)(page + pg);
    memset(page, 0, 2 * pg);
    dead->magic = MAGIC('P', 'O', 'O', 'L'); live->magic = MAGIC('P', 'O', 'O', 'L');
    static uint8_t storage[4096];
    tex_t t = {0}; t.mem = storage;
    g_snap_dead_tex = 0;
    mprotect(page, pg, PROT_NONE);   // 游戏把池所在内存撤成不可访问
    t.pool = dead; CHECK(!snap_tex_live(&t), "① 池对象在不可访问的页上：判不活、不读它（原先 SIGBUS）");
    mprotect(page, pg, PROT_READ | PROT_WRITE); dead->magic = 0;   // 池还在可读内存里、已收尾（nvnMemoryPoolFinalize 清 magic）
    CHECK(!snap_tex_live(&t), "② 池已收尾（magic 0）：不活");
    t.pool = live; CHECK(snap_tex_live(&t), "③ 池对象可读、magic = POOL：活");
    t.pool = NULL; CHECK(snap_tex_live(&t), "④ 不在池里的贴图：照旧交给 tex_mtl");
    CHECK(g_snap_dead_tex == 2, "不活的计数 %d（期望 2）", g_snap_dead_tex);
    {
        uint8_t *q = mmap(NULL, 3 * pg, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0); memset(q, 0, 3 * pg);
        pool_t *d = (pool_t *)q, *z = (pool_t *)(q + pg), *l = (pool_t *)(q + 2 * pg);
        d->magic = l->magic = MAGIC('P', 'O', 'O', 'L'); z->magic = 0;
        const pool_t *pools[6] = {d, d, z, l, NULL, d};
        g_treg = calloc(8, sizeof *g_treg); g_ntreg = 8;
        for (int i = 0; i < 6; i++) { g_treg[i + 1].ok = 1; g_treg[i + 1].gone = i == 5; g_treg[i + 1].t.pool = (void *)pools[i]; g_treg[i + 1].t.serial = 9000 + (uint64_t)i; }
        mprotect(q, pg, PROT_NONE);
        fflush(stdout); pid_t c = fork(); if (!c) { signal(SIGBUS, SIG_DFL); signal(SIGSEGV, SIG_DFL); _exit(tex_storage_live(&g_treg[1])); }
        int st = 0; waitpid(c, &st, 0); CHECK(WIFSIGNALED(st), "负对照：不清登记就遍历，读池对象收到信号（%d）", WIFSIGNALED(st) ? WTERMSIG(st) : 0);
        int ids = 0, nd = snap_drop_dead_pools(&ids);
        CHECK(nd == 2 && ids == 3, "⑤ 死池 %d 个（期望 2）、受影响登记 %d 张（期望 3）", nd, ids);
        CHECK(g_treg[1].gone && g_treg[2].gone && g_treg[3].gone, "⑤ 三张标成已释放");
        CHECK(!g_treg[4].gone && !g_treg[5].gone, "⑤ 活池与没有池的不动");
        CHECK(!tex_storage_live(&g_treg[1]) && !tex_storage_live(&g_treg[3]), "⑤ 池表遍历判不活、不读池对象");
        tex_t cand = {0}; cand.pool = d; cand.mem = storage; CHECK(!tp_storage_ok(&cand), "⑥ 首用预传候选副本挂死池：判 0、不崩");
    }
    printf("%s t_snap_tex_live：%u 项，失败 %u\n", failures ? "✗" : "✓", checks, failures);
    return failures ? 1 : 0;
} }
