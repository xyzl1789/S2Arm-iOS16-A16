// 即时存档读游戏内存走只读别名（runtime/src/snapalias.h，D-KNAN）。期望按语义手写，不跑被测实现推算：
//   ① 原页设成不可访问：经别名（滑动块 snap_alias_at）读到写进去的内容；读完原页权限仍是不可访问（别名不动原页）
//   ② 扫描时建过别名、之后原页被设成不可访问（模拟写跟踪 s2a_track_reprotect 把 GPU 改过的页设 NONE 撞上存档）：压缩那一步按段重新建别名（snap_alias_map），内容照样读对
//   ③ 负对照：同一页在子进程里直接读（原先第二步的读法）→ 子进程被信号杀掉（SIGBUS / SIGSEGV）
//   ④ 最大权限没有读的段：建别名回 NULL（调用方放弃这次存档，不崩）
#include "../src/snapalias.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (c) printf("✓ " __VA_ARGS__); else { fails++; printf("✗ " __VA_ARGS__); } putchar('\n'); } while (0)

static int prot_of(uint64_t a) {   // 原页当前权限（vm_region）
    vm_address_t r = (vm_address_t)a; vm_size_t sz = 0; vm_region_basic_info_data_64_t info; mach_msg_type_number_t cnt = VM_REGION_BASIC_INFO_COUNT_64; mach_port_t obj = MACH_PORT_NULL;
    if (vm_region_64(mach_task_self(), &r, &sz, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &cnt, &obj) != KERN_SUCCESS || r > a) return -1;
    return info.protection;
}

int main(void) {
    const uint64_t pg = (uint64_t)getpagesize(), npg = 8, n = npg * pg;
    uint8_t *m = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (m == MAP_FAILED) { printf("✗ mmap 失败\n"); return 1; }
    for (uint64_t i = 0; i < n; i++) m[i] = (uint8_t)(i * 7 + 3);   // 每页内容不同，手算期望 = (i * 7 + 3) & 0xff
    uint64_t base = (uint64_t)(uintptr_t)m, p2 = base + 2 * pg, p5 = base + 5 * pg;

    // ① 第 2 页设成不可访问，经滑动块读
    mprotect((void *)(uintptr_t)p2, pg, PROT_NONE);
    snap_alias blk = {0};
    const uint8_t *q = snap_alias_at(&blk, p2, pg, base, base + n, 4 * pg);
    int ok1 = q != NULL; for (uint64_t i = 0; ok1 && i < pg; i++) ok1 = q[i] == (uint8_t)((2 * pg + i) * 7 + 3);
    CHECK(ok1, "① 不可访问的原页经别名读到写进去的内容（%llu 字节）", (unsigned long long)pg);
    CHECK(prot_of(p2) == VM_PROT_NONE, "① 读完原页权限仍是不可访问（实际 %d）", prot_of(p2));

    // ② 第 5 页扫描时可读（滑动块已覆盖它）；之后原页被设成不可访问，压缩那一步按段重新建别名
    const uint8_t *q5 = snap_alias_at(&blk, p5, pg, base, base + n, 4 * pg);
    int ok2a = q5 != NULL && q5[0] == (uint8_t)((5 * pg) * 7 + 3);
    snap_alias_unmap(&blk);
    mprotect((void *)(uintptr_t)p5, pg, PROT_NONE);   // 模拟写跟踪在扫描之后把这一页设成不可访问
    snap_alias seg; const uint8_t *s = snap_alias_map(&seg, base + 4 * pg, 4 * pg);   // 压缩那一步：一段 4 页（含第 5 页）
    int ok2 = ok2a && s != NULL; for (uint64_t i = 0; ok2 && i < 4 * pg; i++) ok2 = s[i] == (uint8_t)((4 * pg + i) * 7 + 3);
    snap_alias_unmap(&seg);
    CHECK(ok2, "② 扫描后被设成不可访问的页，压缩时经段别名读对（4 页 %llu 字节）", (unsigned long long)(4 * pg));

    // ③ 负对照：子进程直接读第 5 页（原先的读法）
    pid_t c = fork();
    if (c == 0) { volatile uint8_t v = *(volatile uint8_t *)(uintptr_t)p5; (void)v; _exit(0); }
    int st = 0; waitpid(c, &st, 0);
    CHECK(WIFSIGNALED(st) && (WTERMSIG(st) == SIGBUS || WTERMSIG(st) == SIGSEGV), "③ 负对照：直接读这一页，子进程被信号 %d 杀掉（期望 SIGBUS 10 / SIGSEGV 11）", WIFSIGNALED(st) ? WTERMSIG(st) : 0);

    // ④ 最大权限没有读的段：建别名回 NULL
    uint8_t *x = mmap(NULL, pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    int okx = x != MAP_FAILED && !mprotect(x, pg, PROT_NONE);
    if (okx) { vm_protect(mach_task_self(), (vm_address_t)x, pg, TRUE, VM_PROT_NONE); }   // 最大权限也去掉读
    snap_alias xa; const uint8_t *xq = okx ? snap_alias_map(&xa, (uint64_t)(uintptr_t)x, pg) : (const uint8_t *)1;
    CHECK(okx && xq == NULL, "④ 最大权限没有读的段建别名回 NULL（调用方放弃存档、不崩）");

    printf("%s t_snap_alias：%d 项里 %d 项不符\n", fails ? "✗" : "✓", checks, fails);   // 门禁 runtime/gate.sh 只认「✓ t_」/「✗ t_」开头的结论行
    return fails ? 1 : 0;
}
