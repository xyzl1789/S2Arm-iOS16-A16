// t_snap_memfile：即时存档页内容文件的读法（snap_memfile.h）。真的占满地址空间，只留小空洞：
//   ① 负对照：3 GB 文件整份 mmap 必失败（改前的写法）② 同一状态下逐条读成功，条数 / 总长 / 内容逐条对上（期望按写入时手算）
//   ③ 记录截断、头截断、存盘长大于长：扫描失败并点名 ④ 读线程数：缓冲合计 ≤ 64 MB
#include "../src/snap_memfile.h"
#include <fcntl.h>
#include <string.h>
#include <sys/mman.h>
static int bad;
static void ck(int ok, const char *what, unsigned long long got, unsigned long long want) { printf("%s %s：%llu（期望 %llu）\n", ok ? "✓" : "✗", what, got, want); if (!ok) bad++; }
#define CH (8ull << 20)
#define NREC 400   // 400 条 × 8 MB = 3200 MB
static int mk(const char *p, int cut) {   // 稀疏文件：头真写，数据全零；每条数据开头写序号
    int fd = open(p, O_RDWR | O_CREAT | O_TRUNC, 0600); uint64_t off = 0;
    for (int i = 0; i < NREC; i++) { uint64_t hd[3] = {0x7000000000ull + (uint64_t)i * CH, CH, CH}, tag = (uint64_t)i; pwrite(fd, hd, sizeof hd, (off_t)off); pwrite(fd, &tag, 8, (off_t)off + 24); off += 24 + CH; }
    uint64_t z = 0; pwrite(fd, &z, 8, (off_t)off); ftruncate(fd, (off_t)(off + 8 - (uint64_t)cut)); return fd;
}
int main(void) {
    const char *td = getenv("TMPDIR"); char p[1024]; snprintf(p, sizeof p, "%s/t_snap_memfile.bin", td && *td ? td : "/tmp");
    static uint8_t buf[CH];   // 静态缓冲：占满地址空间前就在
    static char err[512]; s2a_memrec *rv; int nr; uint64_t raw, maxcl; int fd = mk(p, 0);
    { void *m0 = mmap(NULL, (size_t)NREC * CH, PROT_READ, MAP_PRIVATE, fd, 0); ck(m0 != MAP_FAILED, "⓪ 占满之前：同一份映射成功（证明失败来自空洞不够）", m0 != MAP_FAILED, 1); if (m0 != MAP_FAILED) munmap(m0, (size_t)NREC * CH); }
    // 占满：从大到小一路占 PROT_NONE，直到 1 GB 一块也占不到（只剩小空洞）；占之前先放下几块小的留给 libc
    uint64_t held = 0; for (uint64_t sz = 1ull << 46; sz >= 1ull << 30; sz >>= 1) for (;;) { void *q = mmap(NULL, sz, PROT_NONE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0); if (q == MAP_FAILED) break; held += sz; if (held > 1ull << 48) break; }
    void *m = mmap(NULL, (size_t)NREC * CH, PROT_READ, MAP_PRIVATE, fd, 0); int me = errno;
    ck(m == MAP_FAILED && me == ENOMEM, "① 负对照：占满后整份映射 3200 MB 失败、errno 是内存不足（12）", m == MAP_FAILED ? (unsigned long long)me : 0, ENOMEM);
    int r = s2a_memfile_index(fd, &rv, &nr, &raw, &maxcl, err, sizeof err); ck(r == 0, "② 扫描成功", (unsigned long long)r, 0);
    ck(nr == NREC, "② 条数", (unsigned long long)nr, NREC); ck(raw == NREC * CH, "② 总长", raw, NREC * CH); ck(maxcl == CH, "② 最大存盘长", maxcl, CH);
    int okc = 0; for (int i = 0; i < nr; i++) { if (s2a_memfile_read(fd, buf, rv[i].cl, rv[i].o)) break; uint64_t tag; memcpy(&tag, buf, 8); okc += tag == (uint64_t)i && rv[i].a == 0x7000000000ull + (uint64_t)i * CH && buf[CH - 1] == 0; }
    ck(okc == NREC, "② 逐条读出且内容对上", (unsigned long long)okc, NREC); free(rv);
    int rt = s2a_memfile_read(fd, buf, 16, (uint64_t)NREC * (24 + CH) + 8); ck(rt == -1, "② 读过文件尾回失败（-1）", (unsigned long long)(rt == -1), 1);
    close(fd); fd = mk(p, 100); r = s2a_memfile_index(fd, &rv, &nr, &raw, &maxcl, err, sizeof err);   // 砍掉末条数据的最后 92 字节
    ck(r == -1 && strstr(err, "不完整"), "③ 末条数据被截断：失败并点名", (unsigned long long)(r == -1), 1); printf("   %s\n", err); close(fd);
    fd = mk(p, 0); { uint64_t hd[3] = {1, 8, 9}; pwrite(fd, hd, sizeof hd, 0); } r = s2a_memfile_index(fd, &rv, &nr, &raw, &maxcl, err, sizeof err);
    ck(r == -1, "③ 存盘长大于长：失败", (unsigned long long)(r == -1), 1); close(fd);
    fd = mk(p, 0); ftruncate(fd, 24 + (off_t)CH + 10); r = s2a_memfile_index(fd, &rv, &nr, &raw, &maxcl, err, sizeof err);
    ck(r == -1, "③ 第 2 条头只剩 10 字节：失败", (unsigned long long)(r == -1), 1); close(fd); unlink(p);
    {   // ⑤ 10 万条小记录（64–1063 字节，存盘长 = 长 − 8）：头落在读窗口边界上也对，逐条核地址 / 长 / 偏移；期望按写入时逐条累加
        fd = open(p, O_RDWR | O_CREAT | O_TRUNC, 0600); uint64_t off = 0, wsum = 0; static uint8_t small[1100]; const int N = 100000; int bo = 0;
        for (int i = 0; i < N; i++) { uint64_t n = 64 + (uint64_t)(i * 37 % 1000), hd[3] = {0x100000ull + (uint64_t)i, n, n - 8}; pwrite(fd, hd, sizeof hd, (off_t)off); off += 24; pwrite(fd, small, n - 8, (off_t)off); off += n - 8; wsum += n; }
        uint64_t z = 0; pwrite(fd, &z, 8, (off_t)off); r = s2a_memfile_index(fd, &rv, &nr, &raw, &maxcl, err, sizeof err);
        ck(r == 0 && nr == N, "⑤ 10 万条小记录：条数", (unsigned long long)nr, N); ck(raw == wsum, "⑤ 原始总长", raw, wsum); uint64_t eo = 0;
        for (int i = 0; i < nr; i++) { uint64_t n = 64 + (uint64_t)(i * 37 % 1000); if (rv[i].a != 0x100000ull + (uint64_t)i || rv[i].n != n || rv[i].cl != n - 8 || rv[i].o != eo + 24) bo++; eo += 24 + n - 8; }
        ck(bo == 0, "⑤ 地址 / 长 / 存盘长 / 偏移逐条对上（不符条数）", (unsigned long long)bo, 0); free(rv); close(fd); unlink(p); }
    ck(s2a_memfile_workers(6, CH) == 6, "④ 6 核、每线程 8 MB", s2a_memfile_workers(6, CH), 6); ck(s2a_memfile_workers(16, CH) == 8, "④ 16 核、每线程 8 MB：合计 64 MB", s2a_memfile_workers(16, CH), 8);
    ck(s2a_memfile_workers(6, 200ull << 20) == 1, "④ 单条超上限：1 个线程", s2a_memfile_workers(6, 200ull << 20), 1);
    printf("%s t_snap_memfile：%d 处不符（占住 %llu GB）\n", bad ? "✗" : "✓", bad, (unsigned long long)(held >> 30)); return bad != 0;
}
