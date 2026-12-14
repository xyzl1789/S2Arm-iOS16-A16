// 即时存档「恢复局接着记」：服务层重建请求表（SnapLog.cs RebuildTable）在重放收尾里就要问「第 N 条建的句柄还活着吗」、收掉的请求要连句柄日志一起删，
//   这时原生层必须已经接上快照里的句柄日志。原先接日志在之后（snapshot.c snap_live_after_restore），问的是空日志：
//   一律答「没活着的」，已关会话上建过活句柄的请求被收掉；删的也没删在要接的日志里、之后整份照抄回来。再存一次再恢复，那个句柄格就空着。
// 场景取自一款生活模拟游戏的快照（程序号 01006F8002326000）：格 98 代 139 是第 168 条建的会话、后来关了；格 98 代 193 是第 194 条（取字体共享内存）建的共享内存，
//   一直活着，它所在的字体服务会话第 195 条关了。期望（按这份日志手算）：
//   接日志前后问第 194 条都答「活着」；第 168 条答「没活着」，收掉后它的建 / 关两条从要接的日志里删掉，接完日志只剩第 194 条建的那一项（0x608062）
#define main base_thread_suite_main
#include "t_thread.c"
#undef main
typedef struct { uint8_t op, cs; uint16_t pin; uint32_t h, kind; int32_t ctx, after; uint64_t a, b; uint32_t c, uid; } lr_rec;
int s2a_snap_hlog_load(FILE *f); int s2a_snap_hlog_save(FILE *f); void s2a_snap_hlog_continue(void);
int s2a_snap_seq_live(int seq); void s2a_snap_hlog_forget(int seq);
void s2a_snap_kernel_fresh(void);
uint64_t s2a_test_hlog_scans(void); void s2a_test_hlog_scans_reset(void);
static int bad_lr;
#define CK(c, ...) do { if (c) printf("通 " __VA_ARGS__); else { printf("不通 " __VA_ARGS__); bad_lr = 1; } printf("\n"); } while (0)
static int saved(lr_rec *out, int cap) {   // 此刻要存的句柄日志：项数，前 cap 项拷进 out
    char *buf = calloc(1, 512u << 10); FILE *f = fmemopen(buf, 512u << 10, "wb"); if (!f) { free(buf); return -1; }
    s2a_snap_hlog_save(f); fclose(f);
    int n; memcpy(&n, buf, 4); for (int i = 0; i < n && i < cap; i++) memcpy(&out[i], buf + 4 + sizeof *out * (size_t)i, sizeof *out);
    free(buf);
    return n;
}
int main(void) {
    enum { SESSION = 4, SHMEM = 5 };
    lr_rec r[] = {
        {0, 1, 0, 139u << 15 | 98, SESSION, 168, 167, 0, 0, 0, 301},
        {1, 1, 0, 139u << 15 | 98, SESSION, 0, 170, 0, 0, 0, 0},
        {0, 1, 0, 193u << 15 | 98, SHMEM, 194, 193, 0, 0, 0, 302},
    };
    int n = (int)(sizeof r / sizeof r[0]); char buf[4096]; size_t len = 0;
    memcpy(buf, &n, 4); len = 4; memcpy(buf + len, r, sizeof r); len += sizeof r;
    FILE *f = fmemopen(buf, len, "rb"); CK(f && !s2a_snap_hlog_load(f), "快照句柄日志读得进（%d 项）", n); if (f) fclose(f);
    // 重放收尾里服务层重建请求表（此时游戏线程还没放开、还没调 s2a_snap_hlog_continue）
    CK(s2a_snap_seq_live(194) == 1, "重建请求表时问第 194 条（建格 98 代 193 的共享内存）：活着（期望 1）");
    CK(s2a_snap_seq_live(168) == 0, "第 168 条建的会话后来关了：没活着（期望 0）");
    s2a_snap_hlog_forget(168);   // 第 168 条随它的对象收掉
    s2a_snap_hlog_continue();    // snap_live_after_restore：接着记
    lr_rec o[4]; int m = saved(o, 4);
    CK(m == 1 && o[0].op == 0 && o[0].h == (193u << 15 | 98) && o[0].ctx == 194,
       "接完日志后要存的句柄日志：%d 项（期望 1 项：第 194 条建 0x608062），首项 建/关 %d 值 %#x 请求 %d", m, m > 0 ? o[0].op : -1, m > 0 ? o[0].h : 0, m > 0 ? o[0].ctx : -1);
    CK(s2a_snap_seq_live(194) == 1, "接完日志后第 194 条仍活着");

    // 同一请求建 2 个句柄、与 pin 钉住、及 kernel_fresh 清空索引的正确性
    s2a_snap_kernel_fresh();
    CK(s2a_snap_seq_live(194) == 0, "kernel_fresh 后旧请求 194 不再活着");
    lr_rec r2[] = {
        {0, 1, 0, 10u << 15 | 1, SESSION, 500, 499, 0, 0, 0, 401},
        {0, 1, 0, 11u << 15 | 2, SESSION, 500, 499, 0, 0, 0, 402},
        {1, 1, 0, 10u << 15 | 1, SESSION, 0, 501, 0, 0, 0, 0},
        {0, 1, 1, 12u << 15 | 3, SESSION, 502, 501, 0, 0, 0, 403},   // 被 pin 钉住，即使后来关了也不能被 forget 删掉
        {1, 1, 0, 12u << 15 | 3, SESSION, 0, 503, 0, 0, 0, 0},
    };
    int n2 = (int)(sizeof r2 / sizeof r2[0]); size_t len2 = 4 + sizeof r2;
    memcpy(buf, &n2, 4); memcpy(buf + 4, r2, sizeof r2);
    f = fmemopen(buf, len2, "rb"); CK(f && !s2a_snap_hlog_load(f), "同请求多句柄场景读得进（%d 项）", n2); if (f) fclose(f);
    CK(s2a_snap_seq_live(500) == 1, "请求 500 建 2 个句柄只关 1 个时：仍活着（1）");
    CK(s2a_snap_seq_live(502) == 0, "请求 502 建的句柄已关：live=0");
    s2a_snap_hlog_forget(502);
    CK(saved(o, 0) == 5, "pin 钉住的请求 502 调 forget 不删记录（仍 5 项）");
    // 再把第 2 个也关了后重新装载验证 forget 移除 2 对
    lr_rec r3[6]; memcpy(r3, r2, sizeof r2);
    r3[5] = (lr_rec){1, 1, 0, 11u << 15 | 2, SESSION, 0, 504, 0, 0, 0, 0};
    int n3 = 6; size_t len3 = 4 + sizeof r3;
    memcpy(buf, &n3, 4); memcpy(buf + 4, r3, sizeof r3);
    f = fmemopen(buf, len3, "rb"); CK(f && !s2a_snap_hlog_load(f), "全关场景读得进（%d 项）", n3); if (f) fclose(f);
    CK(s2a_snap_seq_live(500) == 0, "请求 500 建的 2 个句柄全关后：live=0");
    s2a_snap_hlog_forget(500);
    s2a_snap_hlog_continue();
    CK(saved(o, 4) == 2 && o[0].ctx == 502, "forget 500 后只剩请求 502 的建/关 2 项");

    // 规模回归与扫描步数测试（4000 条句柄日志 × 4000 次无句柄请求检查）：期望 O(1) 零全表线性扫描
    s2a_snap_kernel_fresh();
    enum { SCALE_LOG = 4000, SCALE_Q = 4000 };
    lr_rec *big = calloc(SCALE_LOG, sizeof *big);
    int bcnt = 0;
    for (int i = 0; i < 1999; i++) {
        uint32_t hh = ((uint32_t)(i + 20) << 15) | (uint32_t)((i % 200) + 10);
        big[bcnt++] = (lr_rec){0, 1, 0, hh, SESSION, 10000 + i, 9999 + i, 0, 0, 0, (uint32_t)(1000 + i)};
        big[bcnt++] = (lr_rec){1, 1, 0, hh, SESSION, 0, 10000 + i, 0, 0, 0, 0};
    }
    // 末尾再放 1 条仍活着的请求（20000）
    big[bcnt++] = (lr_rec){0, 1, 0, (500u << 15) | 77, SHMEM, 20000, 19999, 0, 0, 0, 99999};
    size_t bsz = 4 + (size_t)bcnt * sizeof *big;
    char *bbuf = malloc(bsz);
    memcpy(bbuf, &bcnt, 4); memcpy(bbuf + 4, big, (size_t)bcnt * sizeof *big);
    f = fmemopen(bbuf, bsz, "rb"); CK(f && !s2a_snap_hlog_load(f), "规模夹具读得进（%d 项）", bcnt); if (f) fclose(f);
    free(big); free(bbuf);
    s2a_snap_hlog_continue();
    s2a_test_hlog_scans_reset();
    struct timespec ts0, ts1; clock_gettime(CLOCK_MONOTONIC, &ts0);
    int bad_ans = 0;
    for (int q = 0; q < SCALE_Q; q++) {
        int u = 30000 + q;
        if (s2a_snap_seq_live(u) != 0) bad_ans++;
        s2a_snap_hlog_forget(u);
    }
    clock_gettime(CLOCK_MONOTONIC, &ts1);
    double ms = (double)(ts1.tv_sec - ts0.tv_sec) * 1000.0 + (double)(ts1.tv_nsec - ts0.tv_nsec) / 1e6;
    uint64_t scans = s2a_test_hlog_scans();
    CK(bad_ans == 0 && scans == 0, "4000 项句柄日志 × 4000 次无句柄请求检查：错答 %d、全表扫描步数 %llu（期望 0，耗时 %.2f ms）",
       bad_ans, (unsigned long long)scans, ms);
    CK(s2a_snap_seq_live(20000) == 1 && s2a_snap_seq_live(10000) == 0, "规模查完后原有句柄状态不变（20000 活=1，10000 已关=0）");

    printf(bad_lr ? "✗ t_snap_live_rebuild：有不通\n" : "✓ t_snap_live_rebuild：全部通过\n");
    return bad_lr;
}
