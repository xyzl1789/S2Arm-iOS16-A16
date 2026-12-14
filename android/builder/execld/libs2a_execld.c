/* libs2a_execld.so — LD_PRELOAD shim for the on-device packer's glibc guest (Android W^X).
 *
 * Android 10+ forbids an app with targetSdk >= 29 to execve() files in its own data directory
 * (SELinux: untrusted_app may not execute app_data_file). It may still mmap them executable, so
 * the glibc dynamic loader shipped in the APK's native library directory (S2A_LDSO) can load
 * any guest program from the data directory: `ld.so <program> args…` (vivo 12-05: T2 / T4b).
 * The guest itself (bash, python, coreutils, dotnet) spawns children with plain execve(), which
 * the kernel refuses. This shim rewrites those calls:
 *   execve(path, argv, envp) → execve(S2A_LDSO, [S2A_LDSO, "--argv0", argv[0], path, argv[1..]], envp')
 * when path is a dynamically linked ELF whose PT_INTERP is a glibc loader (ld-linux*), or a
 * "#!" script whose interpreter is one (the interpreter becomes the program, as the kernel
 * would do). A bionic program (PT_INTERP /system/bin/linker*, e.g. /system/bin/sh, or a "#!" script run by one)
 * is exec'd as is but without LD_PRELOAD / LD_LIBRARY_PATH: those name this glibc shim and the rootfs's glibc
 * libraries, which Android's linker would try to load into the bionic process. Anything else (static ELF, other
 * loaders) goes to the kernel unchanged. envp' = envp with S2A_SELF_EXE=<path>, so the child's
 * readlink / realpath of /proc/self/exe (which names the loader) answer the program instead:
 * the dotnet muxer locates hostfxr from its own path this way.
 *
 * Unset S2A_LDSO = every call goes straight to the kernel (zero intervention on a desktop host).
 * S2A_LDSO_BOOT="<linker64>\t<apk>!/lib/arm64-v8a/libs2a_gldboot.so" (optional) puts that bionic trampoline in
 * front of the loader, for apps whose native libraries stay inside the APK (vivo 12-05 T7: linker64 cannot start
 * glibc's ld.so directly). In that mode the child's LD_PRELOAD / LD_LIBRARY_PATH travel as S2A_GLD_PRELOAD /
 * S2A_GLD_LIBPATH: linker64 reads the real names itself and would link the bionic trampoline against the glibc
 * libraries they name (vivo 12-06 T9: "libc.so has bad ELF magic"); the trampoline renames them back for ld.so.
 * Child-safe: execve may run between vfork() and exec, so the rewrite uses only stack buffers
 * and raw syscalls (no malloc, no locks, no stdio).
 * glibc's execv / execvp / execvpe / execl* / posix_spawn* call the internal __execve, which an
 * interposer cannot see, so those entry points are reimplemented here on top of execve.
 * Scrubbed environments: guest tools that build a child environment from an allowlist (the Android packer's
 * build_environment, the job layer's env() dropping S2A_*) would leave S2A_LDSO out, and the child exec would go
 * to the kernel and fail with EACCES (vivo 12-06: python3 spawned by package.py). The guest variables this process
 * started with (S2A_LDSO, S2A_LDSO_BOOT, LD_PRELOAD, LD_LIBRARY_PATH) are captured at load time; when a child
 * environment lacks S2A_LDSO they are added back (only the keys it lacks). A process started without S2A_LDSO
 * (desktop host) captures nothing and changes nothing.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#define MAX_ARGS 4096
#define MAX_ENVS 4096
#define SELF_KEY "S2A_SELF_EXE="

#ifdef S2A_EXECLD_TEST   /* android/tests/execld_shim_test.c includes this file and records the final exec / spawn */
long s2a_test_execve(const char *p, char *const a[], char *const e[]);
int s2a_test_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *fa, const posix_spawnattr_t *at,
                   char *const argv[], char *const envp[]);
static long raw_execve(const char *p, char *const a[], char *const e[]) { return s2a_test_execve(p, a, e); }
#else
static long raw_execve(const char *p, char *const a[], char *const e[]) { return syscall(SYS_execve, p, a, e); }
#endif

static const char *env_get(char *const envp[], const char *key) {   /* key includes '=' */
    size_t n = strlen(key);
    for (char *const *e = envp; e && *e; e++) if (!strncmp(*e, key, n)) return *e + n;
    return NULL;
}

/* Guest variables of this process, captured at load (static storage: the rewrite may run between vfork() and exec). */
static const char *const GUEST_KEYS[] = {"S2A_LDSO=", "S2A_LDSO_BOOT=", "LD_PRELOAD=", "LD_LIBRARY_PATH=", "S2A_SRC_FDS="};
#define N_GUEST (sizeof GUEST_KEYS / sizeof GUEST_KEYS[0])
static char guest_vars[N_GUEST][2 * PATH_MAX + 32];

static void capture_guest_env(char *const envp[]) {
    for (size_t i = 0; i < N_GUEST; i++) {
        const char *v = env_get(envp, GUEST_KEYS[i]);
        size_t kl = strlen(GUEST_KEYS[i]), vl = v ? strlen(v) : 0;
        guest_vars[i][0] = 0;
        if (v && *v && kl + vl < sizeof guest_vars[i]) { memcpy(guest_vars[i], GUEST_KEYS[i], kl); memcpy(guest_vars[i] + kl, v, vl + 1); }
    }
    if (!guest_vars[0][0]) for (size_t i = 0; i < N_GUEST; i++) guest_vars[i][0] = 0;   /* no S2A_LDSO: not a guest */
}

static void src_load(const char *list);
#ifndef S2A_EXECLD_TEST
__attribute__((constructor)) static void capture_at_load(void) { capture_guest_env(environ); src_load(getenv("S2A_SRC_FDS")); }
#endif

/* envp, or (when it lacks S2A_LDSO and this process is a guest) envp plus the captured guest keys it lacks, in buf. */
static char *const *with_guest_env(char *const envp[], char **buf) {
    if (!guest_vars[0][0] || env_get(envp, "S2A_LDSO=")) return envp;
    int m = 0;
    for (char *const *e = envp; e && *e; e++) { if (m >= MAX_ENVS - (int)N_GUEST - 1) return envp; buf[m++] = *e; }
    for (size_t i = 0; i < N_GUEST; i++) if (guest_vars[i][0] && !env_get(envp, GUEST_KEYS[i])) buf[m++] = guest_vars[i];
    buf[m] = NULL;
    return buf;
}

/* The command that starts the glibc loader: [S2A_LDSO] or, when S2A_LDSO_BOOT="<linker64>\t<boot>" is set,
 * [linker64, boot, S2A_LDSO] (apps that keep native code inside the APK: boot = <apk>!/lib/<abi>/libs2a_gldboot.so,
 * see s2a_gldboot.c). Fills na[0..k), returns k (0 = S2A_LDSO unset); na[0] is what gets exec'd.
 * buf holds the split S2A_LDSO_BOOT copy and must outlive the exec. */
static int loader_cmd(char *const envp[], char **na, char *buf, size_t bufsz) {
    const char *ldso = env_get(envp, "S2A_LDSO=");
    if (!ldso || !*ldso) return 0;
    const char *boot = env_get(envp, "S2A_LDSO_BOOT=");
    int k = 0;
    if (boot && *boot) {
        size_t bl = strlen(boot);
        char *tab = bl < bufsz ? memcpy(buf, boot, bl + 1), strchr(buf, '\t') : NULL;
        if (tab && tab[1]) { *tab = 0; na[k++] = buf; na[k++] = tab + 1; }
    }
    na[k++] = (char *)ldso;
    return k;
}

/* envp' for the rewritten exec into ne (NULL-terminated): drops the old S2A_SELF_EXE, appends self; with the
 * trampoline (boot) LD_PRELOAD / LD_LIBRARY_PATH become S2A_GLD_PRELOAD / S2A_GLD_LIBPATH (built in pre / lib,
 * each PATH_MAX * 2) and stale S2A_GLD_* entries are dropped. Returns the count, -1 with errno set. */
#define GLD_PRE "S2A_GLD_PRELOAD="
#define GLD_LIB "S2A_GLD_LIBPATH="
static int child_env(char *const envp[], char **ne, char *self, int boot, char *pre, char *lib) {
    int m = 0;
    for (char *const *e = envp; e && *e; e++) {
        char *v = *e;
        if (!strncmp(v, SELF_KEY, sizeof SELF_KEY - 1)) continue;
        if (boot) {
            if (!strncmp(v, GLD_PRE, sizeof GLD_PRE - 1) || !strncmp(v, GLD_LIB, sizeof GLD_LIB - 1)) continue;
            int is_pre = !strncmp(v, "LD_PRELOAD=", 11), is_lib = !strncmp(v, "LD_LIBRARY_PATH=", 16);
            if (is_pre || is_lib) {
                const char *key = is_pre ? GLD_PRE : GLD_LIB;
                char *dst = is_pre ? pre : lib;
                const char *val = strchr(v, '=') + 1;
                size_t kl = strlen(key), vl = strlen(val);
                if (kl + vl >= 2 * PATH_MAX) { errno = E2BIG; return -1; }
                memcpy(dst, key, kl); memcpy(dst + kl, val, vl + 1);
                v = dst;
            }
        }
        if (m >= MAX_ENVS - 2) { errno = E2BIG; return -1; }
        ne[m++] = v;
    }
    ne[m++] = self;
    ne[m] = NULL;
    return m;
}

/* What PT_INTERP names: a glibc loader (ld-linux*), Android's linker (/system/bin/linker*), or neither
 * (static / not ELF / unreadable). */
enum { KIND_OTHER = 0, KIND_GLIBC = 1, KIND_BIONIC = 2 };
static int elf_kind(int fd) {
    Elf64_Ehdr h;
    if (pread(fd, &h, sizeof h, 0) != (ssize_t)sizeof h) return KIND_OTHER;
    if (memcmp(h.e_ident, ELFMAG, SELFMAG) || h.e_ident[EI_CLASS] != ELFCLASS64 || h.e_phentsize != sizeof(Elf64_Phdr)) return KIND_OTHER;
    for (unsigned i = 0; i < h.e_phnum && i < 64; i++) {
        Elf64_Phdr ph;
        if (pread(fd, &ph, sizeof ph, (off_t)(h.e_phoff + (Elf64_Off)i * sizeof ph)) != (ssize_t)sizeof ph) return KIND_OTHER;
        if (ph.p_type != PT_INTERP) continue;
        char in[256] = {0};
        size_t len = ph.p_filesz < sizeof in - 1 ? ph.p_filesz : sizeof in - 1;
        if (pread(fd, in, len, (off_t)ph.p_offset) <= 0) return KIND_OTHER;
        if (strstr(in, "/ld-linux")) return KIND_GLIBC;
        if (!strncmp(in, "/system/bin/linker", 18)) return KIND_BIONIC;
        return KIND_OTHER;
    }
    return KIND_OTHER;
}

/* envp for a bionic target: without LD_PRELOAD / LD_LIBRARY_PATH (they name glibc objects). Returns the count,
 * -1 with errno set. Stack only: may run between vfork() and exec. */
static int bionic_env(char *const envp[], char **ne) {
    int m = 0;
    for (char *const *e = envp; e && *e; e++) {
        if (!strncmp(*e, "LD_PRELOAD=", 11) || !strncmp(*e, "LD_LIBRARY_PATH=", 16)) continue;
        if (m >= MAX_ENVS - 1) { errno = E2BIG; return -1; }
        ne[m++] = *e;
    }
    ne[m] = NULL;
    return m;
}

/* Rewrite and exec; returns only on failure (errno set) or when the target is not ours (returns 1). */
static int try_rewrite(const char *path, char *const argv[], char *const envp[], int depth) {
    if (!env_get(envp, "S2A_LDSO=") || depth > 4) return 1;
    int fd = (int)syscall(SYS_openat, AT_FDCWD, path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 1;                                   /* let the kernel report it */
    char head[256];
    ssize_t n = pread(fd, head, sizeof head - 1, 0);
    int kind = n > 0 ? elf_kind(fd) : KIND_OTHER;
    syscall(SYS_close, fd);
    if (n <= 0) return 1;
    head[n] = 0;

    int argc = 0;
    while (argv && argv[argc]) if (++argc >= MAX_ARGS - 8) { errno = E2BIG; return -1; }
    char *na[MAX_ARGS];
    int k = 0;
    if (n > 2 && head[0] == '#' && head[1] == '!') {        /* script: exec the interpreter on it */
        char *s = head + 2, *eol = strchr(s, '\n');
        if (!eol) return 1;
        *eol = 0;
        while (*s == ' ' || *s == '\t') s++;
        char *interp = s;
        while (*s && *s != ' ' && *s != '\t') s++;
        char *arg = NULL;
        if (*s) { *s++ = 0; while (*s == ' ' || *s == '\t') s++; if (*s) { arg = s; size_t l = strlen(arg); while (l && (arg[l - 1] == ' ' || arg[l - 1] == '\t' || arg[l - 1] == '\r')) arg[--l] = 0; } }
        na[k++] = interp;
        if (arg) na[k++] = arg;
        na[k++] = (char *)path;
        for (int i = 1; i < argc; i++) na[k++] = argv[i];
        na[k] = NULL;
        return try_rewrite(interp, na, envp, depth + 1);    /* interpreter is ELF (or another script) */
    }
    if (kind == KIND_BIONIC) {                              /* bionic: as is, minus the glibc preload */
        char *be[MAX_ENVS];
        if (bionic_env(envp, be) < 0) return -1;
        raw_execve(path, argv, be);
        return -1;
    }
    if (kind != KIND_GLIBC) return 1;

    char *ne[MAX_ENVS];
    char self[PATH_MAX + sizeof SELF_KEY];
    size_t pl = strlen(path);
    if (pl >= PATH_MAX) { errno = ENAMETOOLONG; return -1; }
    memcpy(self, SELF_KEY, sizeof SELF_KEY - 1);
    memcpy(self + sizeof SELF_KEY - 1, path, pl + 1);
    char bootbuf[2 * PATH_MAX], pre[2 * PATH_MAX], lib[2 * PATH_MAX];
    k = loader_cmd(envp, na, bootbuf, sizeof bootbuf);
    if (!k) return 1;
    if (child_env(envp, ne, self, k > 1, pre, lib) < 0) return -1;
    na[k++] = "--argv0";
    na[k++] = argc ? argv[0] : (char *)path;
    na[k++] = (char *)path;
    for (int i = 1; i < argc; i++) na[k++] = argv[i];
    na[k] = NULL;
    raw_execve(na[0], na, ne);
    return -1;
}

int execve(const char *path, char *const argv[], char *const envp0[]) {
    char *gbuf[MAX_ENVS];
    char *const *envp = with_guest_env(envp0, gbuf);
    int r = try_rewrite(path, argv, envp, 0);
    if (r < 0) return -1;
    raw_execve(path, argv, envp);   /* syscall() returns -1 with errno set (ENOENT keeps execvpe's PATH walk going) */
    return -1;
}

int execv(const char *path, char *const argv[]) { return execve(path, argv, environ); }

int execvpe(const char *file, char *const argv[], char *const envp[]) {
    if (!*file) { errno = ENOENT; return -1; }   /* glibc 声明 file 非空 */
    if (strchr(file, '/')) return execve(file, argv, envp);
    const char *p = env_get(envp, "PATH=");
    if (!p) p = "/usr/local/bin:/usr/bin:/bin";
    int saw_eacces = 0;
    size_t fl = strlen(file);
    while (1) {
        const char *c = strchr(p, ':');
        size_t dl = c ? (size_t)(c - p) : strlen(p);
        char buf[PATH_MAX];
        if (dl + fl + 2 <= sizeof buf) {
            if (dl) { memcpy(buf, p, dl); buf[dl] = '/'; memcpy(buf + dl + 1, file, fl + 1); }
            else memcpy(buf, file, fl + 1);
            execve(buf, argv, envp);
            if (errno == EACCES) saw_eacces = 1;
            else if (errno != ENOENT && errno != ENOTDIR && errno != ESTALE && errno != ELOOP && errno != ENAMETOOLONG) return -1;
        }
        if (!c) break;
        p = c + 1;
    }
    if (saw_eacces) errno = EACCES;
    return -1;
}

int execvp(const char *file, char *const argv[]) { return execvpe(file, argv, environ); }

#define COLLECT_ARGS(first, ap, out, extra)                                   \
    do {                                                                      \
        int i_ = 0; out[i_++] = (char *)(first);                              \
        while (i_ < MAX_ARGS - 1 && (out[i_] = va_arg(ap, char *)) != NULL) i_++; \
        out[i_] = NULL; extra;                                                \
    } while (0)

int execl(const char *path, const char *arg, ...) {
    char *a[MAX_ARGS]; va_list ap; va_start(ap, arg); COLLECT_ARGS(arg, ap, a, (void)0); va_end(ap);
    return execve(path, a, environ);
}
int execlp(const char *file, const char *arg, ...) {
    char *a[MAX_ARGS]; va_list ap; va_start(ap, arg); COLLECT_ARGS(arg, ap, a, (void)0); va_end(ap);
    return execvp(file, a);
}
int execle(const char *path, const char *arg, ...) {
    char *a[MAX_ARGS]; char **e; va_list ap; va_start(ap, arg); COLLECT_ARGS(arg, ap, a, e = va_arg(ap, char **)); va_end(ap);
    return execve(path, a, e);
}

/* The real posix_spawn (glibc runs the file actions and attributes). */
static int next_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *fa, const posix_spawnattr_t *at,
                      char *const argv[], char *const envp[]) {
#ifdef S2A_EXECLD_TEST
    return s2a_test_spawn(pid, path, fa, at, argv, envp);
#else
    static int (*real)(pid_t *, const char *, const posix_spawn_file_actions_t *, const posix_spawnattr_t *, char *const[], char *const[]);
    if (!real) real = dlsym(RTLD_NEXT, "posix_spawn");
    return real(pid, path, fa, at, argv, envp);
#endif
}

/* "#!" line of path: interp / arg point into line (arg NULL when absent). 0 = ok, -1 = not a script / unreadable. */
static int read_shebang(const char *path, char *line, size_t sz, char **interp, char **arg) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t n = fd >= 0 ? read(fd, line, sz - 1) : -1;
    if (fd >= 0) close(fd);
    if (n <= 2 || line[0] != '#' || line[1] != '!') return -1;
    line[n] = 0;
    char *s = line + 2, *eol = strchr(s, '\n');
    if (!eol) return -1;
    *eol = 0;
    while (*s == ' ' || *s == '\t') s++;
    *interp = s;
    while (*s && *s != ' ' && *s != '\t') s++;
    *arg = NULL;
    if (*s) { *s++ = 0; while (*s == ' ' || *s == '\t') s++; if (*s) *arg = s; }
    return 0;
}

static int path_kind(const char *path) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return KIND_OTHER;
    int k = elf_kind(fd);
    close(fd);
    return k;
}

/* posix_spawn(p): glibc spawns through the internal __execve, so a glibc-guest target is spawned as the loader;
 * a bionic target (or a script whose interpreter is bionic) is spawned as is without the glibc preload. */
static int spawn_impl(pid_t *pid, const char *path, const posix_spawn_file_actions_t *fa, const posix_spawnattr_t *at,
                      char *const argv[], char *const envp0[], int use_path) {
    char *gbuf[MAX_ENVS];
    char *const *envp = with_guest_env(envp0, gbuf);
    static int (*real_spawnp)(pid_t *, const char *, const posix_spawn_file_actions_t *, const posix_spawnattr_t *, char *const[], char *const[]);
    if (!env_get(envp, "S2A_LDSO=")) {
        if (use_path) { if (!real_spawnp) real_spawnp = dlsym(RTLD_NEXT, "posix_spawnp"); return real_spawnp(pid, path, fa, at, argv, envp); }
        return next_spawn(pid, path, fa, at, argv, envp);
    }
    /* glibc still runs the file actions and attributes; it spawns the loader (which is executable from
     * the native library directory) with the rewritten argv instead of the guest file. */
    char *na[MAX_ARGS];
    char resolved[PATH_MAX];
    const char *target = path;
    if (use_path && !strchr(path, '/')) {
        const char *p = env_get(envp, "PATH=");
        if (!p) p = "/usr/local/bin:/usr/bin:/bin";
        target = NULL;
        size_t fl = strlen(path);
        while (p) {
            const char *c = strchr(p, ':');
            size_t dl = c ? (size_t)(c - p) : strlen(p);
            if (dl + fl + 2 <= sizeof resolved) {
                memcpy(resolved, p, dl); resolved[dl] = '/'; memcpy(resolved + dl + 1, path, fl + 1);
                if (!access(resolved, X_OK) || !access(resolved, R_OK)) { target = resolved; break; }
            }
            p = c ? c + 1 : NULL;
        }
        if (!target) return ENOENT;
    }
    int fd = open(target, O_RDONLY | O_CLOEXEC);
    int kind = fd >= 0 ? elf_kind(fd) : KIND_OTHER;
    char head[2] = {0};
    if (fd >= 0) { if (pread(fd, head, 2, 0) != 2) head[0] = 0; close(fd); }
    int script = head[0] == '#' && head[1] == '!';
    char line[256], *interp = NULL, *arg = NULL;
    if (script && read_shebang(target, line, sizeof line, &interp, &arg) < 0) return ENOEXEC;
    if (kind == KIND_BIONIC || (script && path_kind(interp) == KIND_BIONIC)) {
        char *be[MAX_ENVS];
        if (bionic_env(envp, be) < 0) return errno;
        return next_spawn(pid, target, fa, at, argv, be);
    }
    if (kind != KIND_GLIBC && !script) return next_spawn(pid, target, fa, at, argv, envp);
    int argc = 0;
    while (argv && argv[argc] && argc < MAX_ARGS - 8) argc++;
    char bootbuf[2 * PATH_MAX];
    int k = loader_cmd(envp, na, bootbuf, sizeof bootbuf);
    int boot = k > 1;   /* k grows below as arguments are appended */
    const char *self_target = target;
    if (kind != KIND_GLIBC) {   /* "#!" script */
        na[k++] = "--argv0"; na[k++] = interp; na[k++] = interp; self_target = interp;
        if (arg) na[k++] = arg;
        na[k++] = (char *)target;
    } else {
        na[k++] = "--argv0"; na[k++] = argc ? argv[0] : (char *)target; na[k++] = (char *)target;
    }
    for (int i = 1; i < argc; i++) na[k++] = argv[i];
    na[k] = NULL;
    char *ne[MAX_ENVS];
    char self[PATH_MAX + sizeof SELF_KEY];
    snprintf(self, sizeof self, "%s%s", SELF_KEY, self_target);
    char pre[2 * PATH_MAX], lib[2 * PATH_MAX];
    if (child_env(envp, ne, self, boot, pre, lib) < 0) return errno;
    return next_spawn(pid, na[0], fa, at, na, ne);
}

int posix_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *fa, const posix_spawnattr_t *at,
                char *const argv[], char *const envp[]) { return spawn_impl(pid, path, fa, at, argv, envp, 0); }
int posix_spawnp(pid_t *pid, const char *file, const posix_spawn_file_actions_t *fa, const posix_spawnattr_t *at,
                 char *const argv[], char *const envp[]) { return spawn_impl(pid, file, fa, at, argv, envp, 1); }

/* /proc/self/exe names the loader; answer the program the shim (or the app) started. */
static const char *self_exe(void) { const char *s = getenv("S2A_SELF_EXE"); return s && *s ? s : NULL; }
static int is_self_exe(const char *p) { return p && (!strcmp(p, "/proc/self/exe") || !strcmp(p, "/proc/thread-self/exe")); }

ssize_t readlink(const char *p, char *buf, size_t len) {
    const char *s = is_self_exe(p) ? self_exe() : NULL;
    if (s) { size_t l = strlen(s); if (l > len) l = len; memcpy(buf, s, l); return (ssize_t)l; }
    return syscall(SYS_readlinkat, AT_FDCWD, p, buf, len);
}

ssize_t readlinkat(int dirfd, const char *p, char *buf, size_t len) {
    const char *s = is_self_exe(p) ? self_exe() : NULL;
    if (s) { size_t l = strlen(s); if (l > len) l = len; memcpy(buf, s, l); return (ssize_t)l; }
    return syscall(SYS_readlinkat, dirfd, p, buf, len);
}

char *realpath(const char *p, char *resolved) {
    static char *(*real)(const char *, char *);
    if (!real) real = dlsym(RTLD_NEXT, "realpath");
    const char *s = is_self_exe(p) ? self_exe() : NULL;
    return real(s ? s : p, resolved);
}

/* ---- 原件按描述符读（手机出包「玩家自选目录、原地读」） --------------------------------------------------------
 * 原件在玩家用系统目录选择器选的目录里：App 经 ContentResolver 打开，fd_exec.py 收下描述符、设成可继承，在暂存目录建
 * <stage>/<相对路径> → /proc/self/fd/N 的软链，并设 S2A_SRC_FDS="N1,N2,…"（整棵 guest 树继承同号描述符与这个变量）。
 * 按路径再开这份文件安卓一律拒：vivo 12-06 探针两份原件，/proc/self/fd/N 重开与真实路径 open 全是 EACCES
 * （FUSE 按本 App 的 uid 判，App 没有存储权限），描述符本身直读成功。所以只读 open / stat / access 按路径失败、且路径
 * 指向这些描述符之一（/proc/self/fd/N、/proc/thread-self/fd/N、/dev/fd/N，它的真实路径，或直接指向这些名字的软链）时，
 * 改用描述符本身：open → dup 出新号（读写位置拨回 0；与同树其它 dup 共用位置，nx_unpack 走 pread 不受影响，
 * 同一份原件两个进程同时顺序读会互相拨乱——出包流程里没有这种读法），stat → fstat，access（不含写）→ 成功。
 * 只在按路径失败之后才查，正常路径零开销；没设 S2A_SRC_FDS 的进程（桌面）行为不变。
 * glibc 的 fopen 走内部 __open（插不进去），所以 fopen 也接；旧 glibc 链出来的程序（dotnet）调 __xstat* 兼容入口，一并接。 */
#define MAX_SRC 256
static int src_n, src_fd[MAX_SRC];
static char src_real[MAX_SRC][PATH_MAX];   /* /proc/self/fd/N 指向的真实路径（载入时读，可能为空串） */

__attribute__((unused)) static void src_load(const char *list) {
    src_n = 0;
    for (const char *s = list; s && *s && src_n < MAX_SRC;) {
        char *end;
        long v = strtol(s, &end, 10);
        if (end == s || v < 0 || v > 1 << 20) break;
        if (fcntl((int)v, F_GETFD) >= 0) {
            char p[48];
            snprintf(p, sizeof p, "/proc/self/fd/%ld", v);
            ssize_t l = syscall(SYS_readlinkat, AT_FDCWD, p, src_real[src_n], PATH_MAX - 1);
            src_real[src_n][l > 0 ? l : 0] = 0;
            src_fd[src_n++] = (int)v;
        }
        if (*end != ',') break;
        s = end + 1;
    }
}

static int src_by_name(const char *p) {
    static const char *const pre[] = {"/proc/self/fd/", "/proc/thread-self/fd/", "/dev/fd/"};
    for (size_t k = 0; k < sizeof pre / sizeof pre[0]; k++) {
        size_t l = strlen(pre[k]);
        if (strncmp(p, pre[k], l) || !p[l]) continue;
        char *end;
        long v = strtol(p + l, &end, 10);
        if (*end) return -1;
        for (int i = 0; i < src_n; i++) if (src_fd[i] == v) return src_fd[i];
        return -1;
    }
    for (int i = 0; i < src_n; i++) if (src_real[i][0] && !strcmp(p, src_real[i])) return src_fd[i];
    return -1;
}

/* 按路径失败之后：路径（或它直接指向的名字）是原件描述符 → 那个号，否则 -1。errno 保持不动。 */
static int src_match(int dirfd, const char *p, int err) {
    if (!src_n || !p || !*p || (err != EACCES && err != EPERM && err != ENOENT)) return -1;
    int fd = src_by_name(p);
    if (fd >= 0) return fd;
    char t[PATH_MAX];
    ssize_t l = syscall(SYS_readlinkat, dirfd, p, t, sizeof t - 1);
    if (l <= 0) return -1;
    t[l] = 0;
    return src_by_name(t);
}

static int src_ro(int flags) { return (flags & O_ACCMODE) == O_RDONLY && !(flags & (O_CREAT | O_TRUNC | O_DIRECTORY)); }

static int src_dup(int fd, int cloexec) {
    int n = fcntl(fd, cloexec ? F_DUPFD_CLOEXEC : F_DUPFD, 0);
    if (n >= 0) lseek(n, 0, SEEK_SET);
    return n;
}

#define REAL(name, type) static type real_##name; if (!real_##name) real_##name = (type)dlsym(RTLD_NEXT, #name)

static int open_fallback(int r, int dirfd, const char *p, int flags) {
    if (r >= 0 || !src_ro(flags)) return r;
    int e = errno, fd = src_match(dirfd, p, e);
    if (fd < 0) { errno = e; return r; }
    return src_dup(fd, flags & O_CLOEXEC);
}

typedef int (*open_fn)(const char *, int, ...);
typedef int (*openat_fn)(int, const char *, int, ...);
typedef int (*open2_fn)(const char *, int);
typedef int (*openat2_fn)(int, const char *, int);
static mode_t open_mode(int flags, va_list ap) { return (flags & (O_CREAT | O_TMPFILE)) == 0 ? 0 : (mode_t)va_arg(ap, int); }

int open(const char *p, int flags, ...) {
    va_list ap; va_start(ap, flags); mode_t m = open_mode(flags, ap); va_end(ap);
    REAL(open, open_fn);
    return open_fallback(real_open(p, flags, m), AT_FDCWD, p, flags);
}
int open64(const char *p, int flags, ...) {
    va_list ap; va_start(ap, flags); mode_t m = open_mode(flags, ap); va_end(ap);
    REAL(open64, open_fn);
    return open_fallback(real_open64(p, flags, m), AT_FDCWD, p, flags);
}
int openat(int d, const char *p, int flags, ...) {
    va_list ap; va_start(ap, flags); mode_t m = open_mode(flags, ap); va_end(ap);
    REAL(openat, openat_fn);
    return open_fallback(real_openat(d, p, flags, m), d, p, flags);
}
int openat64(int d, const char *p, int flags, ...) {
    va_list ap; va_start(ap, flags); mode_t m = open_mode(flags, ap); va_end(ap);
    REAL(openat64, openat_fn);
    return open_fallback(real_openat64(d, p, flags, m), d, p, flags);
}
int __open_2(const char *p, int flags) { REAL(__open_2, open2_fn); return open_fallback(real___open_2(p, flags), AT_FDCWD, p, flags); }
int __open64_2(const char *p, int flags) { REAL(__open64_2, open2_fn); return open_fallback(real___open64_2(p, flags), AT_FDCWD, p, flags); }
int __openat_2(int d, const char *p, int flags) { REAL(__openat_2, openat2_fn); return open_fallback(real___openat_2(d, p, flags), d, p, flags); }
int __openat64_2(int d, const char *p, int flags) { REAL(__openat64_2, openat2_fn); return open_fallback(real___openat64_2(d, p, flags), d, p, flags); }

typedef FILE *(*fopen_fn)(const char *, const char *);
static FILE *fopen_fallback(FILE *f, const char *p, const char *mode) {
    if (f || !mode || mode[0] != 'r' || strchr(mode, '+')) return f;
    int e = errno, fd = src_match(AT_FDCWD, p, e);
    if (fd < 0) { errno = e; return f; }
    int n = src_dup(fd, strchr(mode, 'e') != NULL);
    if (n < 0) return NULL;
    FILE *g = fdopen(n, mode);
    if (!g) { e = errno; close(n); errno = e; }
    return g;
}
FILE *fopen(const char *p, const char *mode) { REAL(fopen, fopen_fn); return fopen_fallback(real_fopen(p, mode), p, mode); }
FILE *fopen64(const char *p, const char *mode) { REAL(fopen64, fopen_fn); return fopen_fallback(real_fopen64(p, mode), p, mode); }

/* stat 家族：跟随软链的才回退（不跟随的看的是暂存目录里的软链本身，按路径就成）。 */
static int stat_fallback(int r, int dirfd, const char *p, int nofollow, struct stat *st) {
    if (r == 0 || nofollow) return r;
    int e = errno, fd = src_match(dirfd, p, e);
    if (fd < 0) { errno = e; return r; }
    return fstat(fd, st);
}
typedef int (*stat_fn)(const char *, struct stat *);
typedef int (*fstatat_fn)(int, const char *, struct stat *, int);
typedef int (*statx_fn)(int, const char *, int, unsigned int, struct statx *);
int stat(const char *restrict p, struct stat *restrict st) { REAL(stat, stat_fn); return stat_fallback(real_stat(p, st), AT_FDCWD, p, 0, st); }
int stat64(const char *restrict p, struct stat64 *restrict st) { REAL(stat64, stat_fn); return stat_fallback(real_stat64(p, (struct stat *)st), AT_FDCWD, p, 0, (struct stat *)st); }
int fstatat(int d, const char *restrict p, struct stat *restrict st, int fl) {
    REAL(fstatat, fstatat_fn);
    return stat_fallback(real_fstatat(d, p, st, fl), d, p, fl & AT_SYMLINK_NOFOLLOW, st);
}
int fstatat64(int d, const char *restrict p, struct stat64 *restrict st, int fl) {
    REAL(fstatat64, fstatat_fn);
    return stat_fallback(real_fstatat64(d, p, (struct stat *)st, fl), d, p, fl & AT_SYMLINK_NOFOLLOW, (struct stat *)st);
}
/* 旧入口只剩兼容版本（dlsym 按缺省版本找不到），aarch64 上 ver 恒为 0、结构同 struct stat：直接走 stat / fstatat。 */
int __xstat(int v, const char *p, struct stat *st) { (void)v; return stat(p, st); }
int __xstat64(int v, const char *p, struct stat *st) { (void)v; return stat(p, st); }
int __fxstatat(int v, int d, const char *p, struct stat *st, int fl) { (void)v; return fstatat(d, p, st, fl); }
int __fxstatat64(int v, int d, const char *p, struct stat *st, int fl) { (void)v; return fstatat(d, p, st, fl); }
int statx(int d, const char *restrict p, int fl, unsigned int mask, struct statx *restrict sx) {
    REAL(statx, statx_fn);
    int r = real_statx(d, p, fl, mask, sx);
    if (r == 0 || (fl & (AT_SYMLINK_NOFOLLOW | AT_EMPTY_PATH))) return r;
    int e = errno, fd = src_match(d, p, e);
    if (fd < 0) { errno = e; return r; }
    return real_statx(fd, "", fl | AT_EMPTY_PATH, mask, sx);
}

typedef int (*access_fn)(const char *, int);
typedef int (*faccessat_fn)(int, const char *, int, int);
static int access_fallback(int r, int dirfd, const char *p, int mode, int nofollow) {
    if (r == 0 || (mode & (W_OK | X_OK)) || nofollow) return r;
    int e = errno;
    if (src_match(dirfd, p, e) < 0) { errno = e; return r; }
    return 0;
}
int access(const char *p, int mode) { REAL(access, access_fn); return access_fallback(real_access(p, mode), AT_FDCWD, p, mode, 0); }
int faccessat(int d, const char *p, int mode, int fl) {
    REAL(faccessat, faccessat_fn);
    return access_fallback(real_faccessat(d, p, mode, fl), d, p, mode, fl & AT_SYMLINK_NOFOLLOW);
}
int euidaccess(const char *p, int mode) { REAL(euidaccess, access_fn); return access_fallback(real_euidaccess(p, mode), AT_FDCWD, p, mode, 0); }
int eaccess(const char *p, int mode) { REAL(eaccess, access_fn); return access_fallback(real_eaccess(p, mode), AT_FDCWD, p, mode, 0); }
