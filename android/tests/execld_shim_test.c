/* execve 垫片 libs2a_execld.c 的改写判定（宿主 Linux / glibc；期望按约定手写）。
 *
 * 本文件 #include 垫片源码并定义 S2A_EXECLD_TEST：最终的 execve 系统调用与真 posix_spawn 换成记录桩，
 * 只看「垫片最后要 exec / spawn 什么、带什么环境」，不真起进程。夹具是临时目录里手写的 ELF 头：
 *   bionic.elf  PT_INTERP = /system/bin/linker64      glibc.elf  PT_INTERP = /lib/ld-linux-aarch64.so.1
 *   static.elf  没有 PT_INTERP                          bsh.sh  "#!<bionic.elf> -e"     gsh.sh  "#!<glibc.elf> -x"
 * 用例：
 *   ① bionic 程序：原样 exec，剥掉 LD_PRELOAD / LD_LIBRARY_PATH，其余变量原样（含 S2A_*）
 *   ② 负对照 glibc 程序：照旧走跳板（linker64 跳板 ld.so --argv0 …），预载以 S2A_GLD_PRELOAD 传、不丢
 *   ③ 负对照 静态 ELF：原样 exec，环境一项不动（LD_PRELOAD 仍在）
 *   ④ 解释器是 bionic 的脚本：exec 解释器，环境剥掉预载；⑤ 负对照 解释器是 glibc 的脚本：走跳板
 *   ⑥ 负对照 S2A_LDSO 没设（桌面）：bionic 目标也不动环境
 *   ⑦ posix_spawn / posix_spawnp（按 PATH 找）：bionic 程序与 bionic 脚本原样 spawn、剥预载；glibc 程序走跳板
 *   ⑧ execvp 按 PATH 找：第一个目录没有、第二个目录有 → 走到第二个目录 exec 成功（桩按内核语义：文件不在返回 -1 / ENOENT，
 *      在就记录并 longjmp 回来当作 exec 成功不返回）；垫片若把 errno 改坏，PATH 走查停在第一个目录，这条红
 *   ⑨ 子环境被白名单洗掉了 S2A_LDSO / LD_*（vivo 12-06：package.py 起 python3 报 EACCES）：本进程是 guest（载入时记下了这四个变量）
 *      → 只补回子环境缺的那几个，照旧走跳板；子环境自己带了的（LD_LIBRARY_PATH）不覆盖；execve 与 posix_spawn 同
 *   ⑩ 负对照 本进程不是 guest（载入时没有 S2A_LDSO）：洗过的子环境原样交内核，一项不补
 */
#define S2A_EXECLD_TEST 1
#include "../builder/execld/libs2a_execld.c"

#include <setjmp.h>
#include <stdint.h>
#include <sys/stat.h>

static int failures, checks;
static char rec_path[PATH_MAX];
static char rec_argv[64][PATH_MAX + 64];
static char rec_env[64][PATH_MAX + 64];
static int rec_argc, rec_envc, rec_calls;

static void record(const char *p, char *const a[], char *const e[]) {
    rec_calls++;
    snprintf(rec_path, sizeof rec_path, "%s", p);
    for (rec_argc = 0; a && a[rec_argc] && rec_argc < 64; rec_argc++) snprintf(rec_argv[rec_argc], sizeof rec_argv[0], "%s", a[rec_argc]);
    for (rec_envc = 0; e && e[rec_envc] && rec_envc < 64; rec_envc++) snprintf(rec_env[rec_envc], sizeof rec_env[0], "%s", e[rec_envc]);
}

static int kernel_mode;        /* ⑧：桩按内核语义答 */
static jmp_buf exec_ok;

long s2a_test_execve(const char *p, char *const a[], char *const e[]) {
    if (kernel_mode) {
        if (access(p, F_OK)) { errno = ENOENT; return -1; }   /* 同 syscall()：返回 -1、errno = ENOENT */
        record(p, a, e);
        longjmp(exec_ok, 1);                                  /* exec 成功不返回 */
    }
    record(p, a, e);
    errno = ENOEXEC;
    return -1;
}

int s2a_test_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *fa, const posix_spawnattr_t *at,
                   char *const argv[], char *const envp[]) {
    (void)fa; (void)at;
    record(path, argv, envp);
    if (pid) *pid = 4242;
    return 0;
}

static void check(int ok, const char *what) {
    checks++;
    printf("%s %s\n", ok ? "✓" : "✗", what);
    if (!ok) failures++;
}

/* got（记录下来的 n 项）逐项等于 want（NULL 结尾）？不等时打印两边 */
static int same(char got[][PATH_MAX + 64], int n, const char *const want[]) {
    int w = 0;
    while (want[w]) w++;
    int ok = n == w;
    for (int i = 0; ok && i < n; i++) ok = !strcmp(got[i], want[i]);
    if (!ok) {
        printf("   真结果（%d 项）:", n);
        for (int i = 0; i < n; i++) printf(" [%s]", got[i]);
        printf("\n   期望（%d 项）:", w);
        for (int i = 0; i < w; i++) printf(" [%s]", want[i]);
        printf("\n");
    }
    return ok;
}

static void expect(const char *what, const char *path, const char *const argv[], const char *const env[]) {
    char buf[512];
    snprintf(buf, sizeof buf, "%s：调用 1 次", what);
    check(rec_calls == 1, buf);
    snprintf(buf, sizeof buf, "%s：目标 %s", what, path);
    if (strcmp(rec_path, path)) printf("   真结果目标: %s\n", rec_path);
    check(!strcmp(rec_path, path), buf);
    snprintf(buf, sizeof buf, "%s：argv", what);
    check(same(rec_argv, rec_argc, argv), buf);
    snprintf(buf, sizeof buf, "%s：环境", what);
    check(same(rec_env, rec_envc, env), buf);
    rec_calls = 0;
}

/* 一个 ELF64 头 + 一个程序头（PT_INTERP 指向 interp；interp 为 NULL 时写 PT_LOAD） */
static void write_elf(const char *path, const char *interp) {
    unsigned char b[512] = {0};
    Elf64_Ehdr *h = (Elf64_Ehdr *)b;
    memcpy(h->e_ident, ELFMAG, SELFMAG);
    h->e_ident[EI_CLASS] = ELFCLASS64;
    h->e_ident[EI_DATA] = ELFDATA2LSB;
    h->e_type = ET_DYN;
    h->e_machine = EM_AARCH64;
    h->e_phoff = sizeof *h;
    h->e_phentsize = sizeof(Elf64_Phdr);
    h->e_phnum = 1;
    Elf64_Phdr *ph = (Elf64_Phdr *)(b + sizeof *h);
    size_t off = sizeof *h + sizeof *ph;
    if (interp) {
        ph->p_type = PT_INTERP;
        ph->p_offset = off;
        ph->p_filesz = strlen(interp) + 1;
        memcpy(b + off, interp, strlen(interp) + 1);
    } else {
        ph->p_type = PT_LOAD;
    }
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(b, 1, sizeof b, f) != sizeof b || fclose(f)) { perror(path); exit(2); }
    chmod(path, 0755);
}

static void write_text(const char *path, const char *text) {
    FILE *f = fopen(path, "w");
    if (!f || fputs(text, f) < 0 || fclose(f)) { perror(path); exit(2); }
    chmod(path, 0755);
}

int main(void) {
    /* TMPDIR 优先（手机 adb shell 下没有 /tmp：/data/local/tmp 上直接跑交叉编的本测试）。
     * 比 PATH_MAX 短 64：下面各路径 = dir + 不超过 16 字节的后缀，gcc -Werror=format-truncation 据此能证不截断 */
    char dir[PATH_MAX - 64];
    const char *tmp = getenv("TMPDIR");
    int n = snprintf(dir, sizeof dir, "%s/s2a-execld-test.XXXXXX", tmp && *tmp ? tmp : "/tmp");
    if (n < 0 || (size_t)n >= sizeof dir) { fprintf(stderr, "TMPDIR 太长\n"); return 2; }
    if (!mkdtemp(dir)) { perror("mkdtemp"); return 2; }
    char bionic[PATH_MAX], glibc[PATH_MAX], stat_elf[PATH_MAX], bsh[PATH_MAX], gsh[PATH_MAX], text[PATH_MAX + 32];
    snprintf(bionic, sizeof bionic, "%s/bionic.elf", dir);
    snprintf(glibc, sizeof glibc, "%s/glibc.elf", dir);
    snprintf(stat_elf, sizeof stat_elf, "%s/static.elf", dir);
    snprintf(bsh, sizeof bsh, "%s/bsh.sh", dir);
    snprintf(gsh, sizeof gsh, "%s/gsh.sh", dir);
    write_elf(bionic, "/system/bin/linker64");
    write_elf(glibc, "/lib/ld-linux-aarch64.so.1");
    write_elf(stat_elf, NULL);
    snprintf(text, sizeof text, "#!%s -e\necho\n", bionic);
    write_text(bsh, text);
    snprintf(text, sizeof text, "#!%s -x\necho\n", glibc);
    write_text(gsh, text);

    char path_env[PATH_MAX + 8];
    snprintf(path_env, sizeof path_env, "PATH=%s", dir);
    char *env[] = {"LD_PRELOAD=/r/usr/lib/s2a/libs2a_execld.so", "KEEP=1", "LD_LIBRARY_PATH=/r/usr/lib/aarch64-linux-gnu",
                   "S2A_LDSO=/r/ld.so", "S2A_LDSO_BOOT=/system/bin/linker64\t/apk!/lib/arm64-v8a/libs2a_gldboot.so",
                   path_env, NULL};
    const char *stripped[] = {"KEEP=1", "S2A_LDSO=/r/ld.so", "S2A_LDSO_BOOT=/system/bin/linker64\t/apk!/lib/arm64-v8a/libs2a_gldboot.so",
                              path_env, NULL};
    char self_glibc[PATH_MAX + 16], self_gsh[PATH_MAX + 16];
    snprintf(self_glibc, sizeof self_glibc, "S2A_SELF_EXE=%s", glibc);
    snprintf(self_gsh, sizeof self_gsh, "S2A_SELF_EXE=%s", glibc);   /* 脚本：程序是解释器 */
    const char *boot_env_glibc[] = {"S2A_GLD_PRELOAD=/r/usr/lib/s2a/libs2a_execld.so", "KEEP=1",
                                    "S2A_GLD_LIBPATH=/r/usr/lib/aarch64-linux-gnu", "S2A_LDSO=/r/ld.so",
                                    "S2A_LDSO_BOOT=/system/bin/linker64\t/apk!/lib/arm64-v8a/libs2a_gldboot.so", path_env, self_glibc, NULL};
    const char *boot_env_gsh[] = {"S2A_GLD_PRELOAD=/r/usr/lib/s2a/libs2a_execld.so", "KEEP=1",
                                  "S2A_GLD_LIBPATH=/r/usr/lib/aarch64-linux-gnu", "S2A_LDSO=/r/ld.so",
                                  "S2A_LDSO_BOOT=/system/bin/linker64\t/apk!/lib/arm64-v8a/libs2a_gldboot.so", path_env, self_gsh, NULL};
    const char *const *unchanged = (const char *const *)env;

    /* ① */
    char *a1[] = {"sh", "-c", "id", NULL};
    check(execve(bionic, a1, env) == -1, "① execve 返回 -1（桩不真 exec）");
    expect("① bionic 程序", bionic, (const char *[]){"sh", "-c", "id", NULL}, stripped);
    /* ② */
    char *a2[] = {"tool", "x", NULL};
    execve(glibc, a2, env);
    expect("② 负对照 glibc 程序走跳板", "/system/bin/linker64",
           (const char *[]){"/system/bin/linker64", "/apk!/lib/arm64-v8a/libs2a_gldboot.so", "/r/ld.so", "--argv0", "tool", glibc, "x", NULL},
           boot_env_glibc);
    /* ③ */
    execve(stat_elf, a2, env);
    expect("③ 负对照 静态 ELF 不动", stat_elf, (const char *[]){"tool", "x", NULL}, unchanged);
    /* ④ */
    char *a4[] = {"bsh", "arg", NULL};
    execve(bsh, a4, env);
    expect("④ bionic 解释器的脚本", bionic, (const char *[]){bionic, "-e", bsh, "arg", NULL}, stripped);
    /* ⑤ */
    char *a5[] = {"gsh", "arg", NULL};
    execve(gsh, a5, env);
    expect("⑤ 负对照 glibc 解释器的脚本走跳板", "/system/bin/linker64",
           (const char *[]){"/system/bin/linker64", "/apk!/lib/arm64-v8a/libs2a_gldboot.so", "/r/ld.so", "--argv0", glibc, glibc, "-x", gsh, "arg", NULL},
           boot_env_gsh);
    /* ⑥ */
    char *desk[] = {"LD_PRELOAD=/x.so", "LD_LIBRARY_PATH=/x", "KEEP=1", NULL};
    execve(bionic, a1, desk);
    expect("⑥ 负对照 没设 S2A_LDSO 不动", bionic, (const char *[]){"sh", "-c", "id", NULL}, (const char *const *)desk);

    /* ⑦ */
    pid_t pid = 0;
    check(posix_spawn(&pid, bionic, NULL, NULL, a1, env) == 0 && pid == 4242, "⑦ posix_spawn 返回 0");
    expect("⑦ spawn bionic 程序", bionic, (const char *[]){"sh", "-c", "id", NULL}, stripped);
    posix_spawn(&pid, bsh, NULL, NULL, a4, env);
    expect("⑦ spawn bionic 解释器的脚本（原样交内核）", bsh, (const char *[]){"bsh", "arg", NULL}, stripped);
    posix_spawn(&pid, glibc, NULL, NULL, a2, env);
    expect("⑦ 负对照 spawn glibc 程序走跳板", "/system/bin/linker64",
           (const char *[]){"/system/bin/linker64", "/apk!/lib/arm64-v8a/libs2a_gldboot.so", "/r/ld.so", "--argv0", "tool", glibc, "x", NULL},
           boot_env_glibc);
    posix_spawn(&pid, gsh, NULL, NULL, a5, env);
    expect("⑦ 负对照 spawn glibc 解释器的脚本走跳板", "/system/bin/linker64",
           (const char *[]){"/system/bin/linker64", "/apk!/lib/arm64-v8a/libs2a_gldboot.so", "/r/ld.so", "--argv0", glibc, glibc, "-x", gsh, "arg", NULL},
           boot_env_gsh);
    posix_spawnp(&pid, "bionic.elf", NULL, NULL, a1, env);
    expect("⑦ posix_spawnp 按 PATH 找到 bionic 程序", bionic, (const char *[]){"sh", "-c", "id", NULL}, stripped);

    /* ⑧ PATH = <dir>/miss:<dir>/hit，程序只在 hit 里（静态 ELF：垫片不改写，直接交内核） */
    char miss[PATH_MAX], hit[PATH_MAX], prog[PATH_MAX], path2[2 * PATH_MAX + 8];
    snprintf(miss, sizeof miss, "%s/miss", dir);
    snprintf(hit, sizeof hit, "%s/hit", dir);
    snprintf(prog, sizeof prog, "%s/hit/tool8", dir);
    mkdir(miss, 0755);
    mkdir(hit, 0755);
    write_elf(prog, NULL);
    snprintf(path2, sizeof path2, "PATH=%s:%s", miss, hit);
    char *env8[] = {"S2A_LDSO=/r/ld.so", path2, NULL};
    char *a8[] = {"tool8", "y", NULL};
    char **saved = environ;
    environ = env8;
    kernel_mode = 1;
    if (!setjmp(exec_ok)) {
        execvp("tool8", a8);
        environ = saved;
        kernel_mode = 0;
        printf("   execvp 返回了：errno=%d（%s）\n", errno, strerror(errno));
        check(0, "⑧ execvp 第一个目录没有、第二个目录有：exec 成功");
    } else {
        environ = saved;
        kernel_mode = 0;
        check(1, "⑧ execvp 第一个目录没有、第二个目录有：exec 成功");
        expect("⑧ execvp 走到第二个目录", prog, (const char *[]){"tool8", "y", NULL}, (const char *[]){"S2A_LDSO=/r/ld.so", path2, NULL});
    }
    unlink(prog); rmdir(hit); rmdir(miss);

    /* ⑨ 本进程是 guest：载入时记下的四个变量（同 env），子环境洗掉了 S2A_LDSO / S2A_LDSO_BOOT / LD_PRELOAD，自带一份 LD_LIBRARY_PATH */
    capture_guest_env(env);
    char *scrub[] = {"KEEP=1", "LD_LIBRARY_PATH=/own", path_env, NULL};
    const char *want9[] = {"KEEP=1", "S2A_GLD_LIBPATH=/own", path_env, "S2A_LDSO=/r/ld.so",
                           "S2A_LDSO_BOOT=/system/bin/linker64\t/apk!/lib/arm64-v8a/libs2a_gldboot.so",
                           "S2A_GLD_PRELOAD=/r/usr/lib/s2a/libs2a_execld.so", self_glibc, NULL};
    const char *argv9[] = {"/system/bin/linker64", "/apk!/lib/arm64-v8a/libs2a_gldboot.so", "/r/ld.so", "--argv0", "tool", glibc, "x", NULL};
    execve(glibc, a2, scrub);
    expect("⑨ 洗过的子环境：补回缺的 guest 变量、走跳板（execve）", "/system/bin/linker64", argv9, want9);
    posix_spawn(&pid, glibc, NULL, NULL, a2, scrub);
    expect("⑨ 洗过的子环境：补回缺的 guest 变量、走跳板（posix_spawn）", "/system/bin/linker64", argv9, want9);
    /* ⑩ 负对照：本进程不是 guest */
    char *no_guest[] = {"KEEP=1", NULL};
    capture_guest_env(no_guest);
    execve(glibc, a2, scrub);
    expect("⑩ 负对照 本进程不是 guest：洗过的子环境原样交内核", glibc, (const char *[]){"tool", "x", NULL}, (const char *const *)scrub);

    unlink(bionic); unlink(glibc); unlink(stat_elf); unlink(bsh); unlink(gsh); rmdir(dir);
    printf("%s execld_shim_test: %d checks, %d failed\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures ? 1 : 0;
}
