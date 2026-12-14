/* libshmredirect.so — LD_PRELOAD shim for the S2Arm builder's Android guest (no chroot).
 *
 * Problem (真机 Y700 实测，v0.7.0 载荷): Android exposes /dev/shm as root:root mode 0000.
 * glibc POSIX named semaphores (sem_open) and shm_open resolve under /dev/shm, and Python's
 * multiprocessing uses both — multiprocessing.synchronize.SemLock (ProcessPoolExecutor's
 * queue locks) and multiprocessing.heap.Arena (sharedctypes.Value, tempfile.mkstemp under
 * /dev/shm). The app uid cannot create anything there, so every guest Python process pool
 * dies before doing any work:
 *   - translator/shader_split.py: FileNotFoundError at cf.ProcessPoolExecutor creation
 *     (extract stage → whole direct library degraded to runtime-only, 离线 0 支);
 *   - graphics/tools/shbake/nxsh_extract.py: PermissionError at mp.Value creation.
 * Upstream desktop hosts (macOS / Linux / Windows) all provide a working shared-memory
 * directory, so the engine code paths are correct — the guest environment was the gap.
 *
 * Fix: when S2A_SHM_DIR is set in the environment, every path under /dev/shm (and every
 * POSIX named-semaphore / shm_open name, which glibc maps to /dev/shm/… internally) is
 * rewritten to that directory — an app-private, writable folder. Desktop semantics are
 * restored without touching any engine code. With S2A_SHM_DIR unset every intercepted
 * call forwards to the real glibc function (dlsym RTLD_NEXT) — zero intervention — so
 * the same .so is harmless on development hosts.
 *
 * Mount scope (终态，不要扩): this shim is mounted only in the extract-stage Python
 * process tree — the stage_extract.sh payload patch is its sole mount point. Preloading
 * it into NativeAOT / dotnet processes segfaults (nx_unpack --inspect, 真机实测; root
 * cause not investigated): do NOT extend it to any other stage (the stage_direct /
 * package trees never see it).
 *
 * Interposition: path-carrying libc entry points only (open/openat/creat/unlink/stat
 * family/access/mkdir) are rewritten under /dev/shm and pass through untouched otherwise;
 * sem_open/sem_unlink/shm_open/shm_unlink forward to the real glibc functions when
 * S2A_SHM_DIR is unset and are self-implemented when it is set (see below). A
 * shared-memory file does not need tmpfs — glibc semaphores are futexes on a mapped
 * file, and multiprocessing's heap arenas are small — so an app-private writable
 * directory (whatever filesystem it sits on) behaves like /dev/shm for these callers.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define SHM_PREFIX "/dev/shm"
#define NAME_PREFIX "sem."   /* glibc sem_open: SHMDIR "sem." + name without the leading '/' */

static char g_dir[4096];
static int g_ready = 0;
static pthread_once_t g_once = PTHREAD_ONCE_INIT;

static void init_dir(void) {
    const char *d = getenv("S2A_SHM_DIR");
    if (d && *d && strlen(d) < sizeof(g_dir) - 4 && d[0] == '/') {
        strcpy(g_dir, d);
        /* drop trailing slashes, keep at least "/" */
        size_t n = strlen(g_dir);
        while (n > 1 && g_dir[n - 1] == '/') g_dir[--n] = '\0';
        g_ready = 1;
    }
}

/* Rewrite a path that lives under /dev/shm; returns NULL when untouched. */
static const char *remap(const char *p) {
    pthread_once(&g_once, init_dir);
    if (!g_ready || !p) return NULL;
    size_t plen = strlen(SHM_PREFIX);
    if (strncmp(p, SHM_PREFIX, plen) != 0) return NULL;
    if (p[plen] != '\0' && p[plen] != '/') return NULL;   /* /dev/shmfoo stays */
    static __thread char buf[4096];
    int n = snprintf(buf, sizeof(buf), "%s%s", g_dir, p + plen);
    return (n > 0 && (size_t)n < sizeof(buf)) ? buf : NULL;
}

/* sem_open/shm_open receive a NAME, not a path; glibc prefixes /dev/shm internally.
 * Keep the same mapping here: <dir>/sem.<name-minus-slash> and <dir>/<name-minus-slash>. */
static const char *remap_name(const char *name, int sem) {
    pthread_once(&g_once, init_dir);
    if (!g_ready || !name || name[0] != '/') return NULL;
    static __thread char buf[4096];
    int n = snprintf(buf, sizeof(buf), "%s/%s%s", g_dir, sem ? NAME_PREFIX : "", name + 1);
    return (n > 0 && (size_t)n < sizeof(buf)) ? buf : NULL;
}

#define REAL(fn)                                                                \
    static __typeof__(fn) *real_##fn;                                           \
    do {                                                                        \
        if (!real_##fn) {                                                       \
            real_##fn = (__typeof__(fn) *)dlsym(RTLD_NEXT, #fn);                \
            if (!real_##fn) { errno = ENOSYS; return -1; }                      \
        }                                                                       \
    } while (0)

/* ---- open family ------------------------------------------------------- */

int open(const char *path, int flags, ...) {
    REAL(open);
    const char *r = remap(path);
    mode_t mode = 0;
    if (flags & (O_CREAT | O_TMPFILE)) {
        va_list ap; va_start(ap, flags); mode = va_arg(ap, mode_t); va_end(ap);
        return real_open(r ? r : path, flags, mode);
    }
    return real_open(r ? r : path, flags);
}

int open64(const char *path, int flags, ...) {
    REAL(open64);
    const char *r = remap(path);
    mode_t mode = 0;
    if (flags & (O_CREAT | O_TMPFILE)) {
        va_list ap; va_start(ap, flags); mode = va_arg(ap, mode_t); va_end(ap);
        return real_open64(r ? r : path, flags, mode);
    }
    return real_open64(r ? r : path, flags);
}

int openat(int dirfd, const char *path, int flags, ...) {
    REAL(openat);
    const char *r = remap(path);
    mode_t mode = 0;
    if (flags & (O_CREAT | O_TMPFILE)) {
        va_list ap; va_start(ap, flags); mode = va_arg(ap, mode_t); va_end(ap);
        return real_openat(dirfd, r ? r : path, flags, mode);
    }
    return real_openat(dirfd, r ? r : path, flags);
}

int creat(const char *path, mode_t mode) {
    REAL(creat);
    const char *r = remap(path);
    return real_creat(r ? r : path, mode);
}

int unlink(const char *path) {
    REAL(unlink);
    const char *r = remap(path);
    return real_unlink(r ? r : path);
}

int unlinkat(int dirfd, const char *path, int flags) {
    REAL(unlinkat);
    const char *r = remap(path);
    return real_unlinkat(dirfd, r ? r : path, flags);
}

/* ---- stat / access / mkdir (os.path.exists / os.access on /dev/shm) ---- */

int stat(const char *path, struct stat *st) {
    REAL(stat);
    const char *r = remap(path);
    return real_stat(r ? r : path, st);
}

int lstat(const char *path, struct stat *st) {
    REAL(lstat);
    const char *r = remap(path);
    return real_lstat(r ? r : path, st);
}

int fstatat(int dirfd, const char *path, struct stat *st, int flags) {
    REAL(fstatat);
    const char *r = remap(path);
    return real_fstatat(dirfd, r ? r : path, st, flags);
}

int access(const char *path, int mode) {
    REAL(access);
    const char *r = remap(path);
    return real_access(r ? r : path, mode);
}

int faccessat(int dirfd, const char *path, int mode, int flags) {
    REAL(faccessat);
    const char *r = remap(path);
    return real_faccessat(dirfd, r ? r : path, mode, flags);
}

int mkdir(const char *path, mode_t mode) {
    REAL(mkdir);
    const char *r = remap(path);
    return real_mkdir(r ? r : path, mode);
}

int mkdirat(int dirfd, const char *path, mode_t mode) {
    REAL(mkdirat);
    const char *r = remap(path);
    return real_mkdirat(dirfd, r ? r : path, mode);
}

/* ---- POSIX shared memory & named semaphores ----------------------------
 * S2A_SHM_DIR unset: forward to the real glibc functions via dlsym(RTLD_NEXT) —
 * zero intervention. Set: they cannot be redirected THROUGH glibc (it always
 * prepends /dev/shm — SHMDIR — to whatever name it receives, and its internal
 * open is not interposable), so both are implemented here against the same
 * glibc layout: a file under S2A_SHM_DIR mapped MAP_SHARED, the semaphore
 * initialized pshared (futexes on shared memory) — what glibc's own sem_open
 * does internally, only under a directory that is writable in this guest. */

sem_t *sem_open(const char *name, int oflag, ...) {
    static int (*real_open)(const char *, int, ...);
    static int (*real_sem_init)(void *, int, unsigned);
    if (!real_open) {
        real_open = (int (*)(const char *, int, ...))dlsym(RTLD_NEXT, "open");
        real_sem_init = (int (*)(void *, int, unsigned))dlsym(RTLD_NEXT, "sem_init");
        if (!real_open || !real_sem_init) { errno = ENOSYS; return (void *)-1; }
    }
    /* S2A_SHM_DIR unset: forward to the real glibc sem_open — zero intervention. */
    pthread_once(&g_once, init_dir);
    if (!g_ready) {
        static sem_t *(*real_sem_open)(const char *, int, ...);
        if (!real_sem_open) {
            real_sem_open = (sem_t *(*)(const char *, int, ...))dlsym(RTLD_NEXT, "sem_open");
            if (!real_sem_open) { errno = ENOSYS; return (void *)-1; }
        }
        mode_t mode = 0; unsigned value = 0;
        if (oflag & O_CREAT) {
            va_list ap; va_start(ap, oflag);
            mode = va_arg(ap, mode_t); value = va_arg(ap, unsigned);
            va_end(ap);
        }
        return real_sem_open(name, oflag, mode, value);
    }
    const char *p = remap_name(name, 1);
    if (!p) { errno = EINVAL; return (void *)-1; }   /* g_ready but name malformed */
    mode_t mode = 0; unsigned value = 0;
    int excl = oflag & O_EXCL;
    if (oflag & O_CREAT) {
        va_list ap; va_start(ap, oflag);
        mode = va_arg(ap, mode_t); value = va_arg(ap, unsigned);
        va_end(ap);
    } else {
        excl = 0;
    }
    int fd = real_open(p, O_RDWR | O_CLOEXEC | O_NOFOLLOW | (oflag & (O_CREAT | O_EXCL)),
                       mode ? mode : 0600);
    if (fd < 0 && excl && errno == EEXIST) return (void *)-1;   /* same as glibc */
    if (fd < 0 && !(oflag & O_CREAT) && errno == ENOENT) return (void *)-1;
    if (fd < 0 && errno == EEXIST && !(oflag & O_EXCL)) {
        /* creator gone between create and open: plain reopen, do not re-init */
        fd = real_open(p, O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0);
    }
    if (fd < 0) return (void *)-1;
    if (ftruncate(fd, sizeof(sem_t)) != 0) { int e = errno; close(fd); errno = e; return (void *)-1; }
    void *mem = mmap(NULL, sizeof(sem_t), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    int e = errno; close(fd); errno = e;
    if (mem == MAP_FAILED) return (void *)-1;
    if ((oflag & O_CREAT) && excl) {
        /* only the winning creator initializes; pshared=1 = futexes on the mapping */
        if (real_sem_init(mem, 1, value) != 0) {
            e = errno; munmap(mem, sizeof(sem_t)); errno = e; return (void *)-1;
        }
    }
    return mem;
}

int sem_unlink(const char *name) {
    /* S2A_SHM_DIR unset: forward to the real glibc sem_unlink — zero intervention. */
    pthread_once(&g_once, init_dir);
    if (!g_ready) {
        static int (*real_sem_unlink)(const char *);
        if (!real_sem_unlink) {
            real_sem_unlink = (int (*)(const char *))dlsym(RTLD_NEXT, "sem_unlink");
            if (!real_sem_unlink) { errno = ENOSYS; return -1; }
        }
        return real_sem_unlink(name);
    }
    static int (*real_unlink)(const char *);
    if (!real_unlink) {
        real_unlink = (int (*)(const char *))dlsym(RTLD_NEXT, "unlink");
        if (!real_unlink) { errno = ENOSYS; return -1; }
    }
    const char *r = remap_name(name, 1);
    if (!r) { errno = EINVAL; return -1; }   /* g_ready but name malformed */
    return real_unlink(r);
}

int shm_open(const char *name, int oflag, mode_t mode) {
    /* S2A_SHM_DIR unset: forward to the real glibc shm_open — zero intervention. */
    pthread_once(&g_once, init_dir);
    if (!g_ready) {
        static int (*real_shm_open)(const char *, int, mode_t);
        if (!real_shm_open) {
            real_shm_open = (int (*)(const char *, int, mode_t))dlsym(RTLD_NEXT, "shm_open");
            if (!real_shm_open) { errno = ENOSYS; return -1; }
        }
        return real_shm_open(name, oflag, mode);
    }
    static int (*real_open)(const char *, int, ...);
    if (!real_open) {
        real_open = (int (*)(const char *, int, ...))dlsym(RTLD_NEXT, "open");
        if (!real_open) { errno = ENOSYS; return -1; }
    }
    const char *p = remap_name(name, 0);
    if (!p) { errno = EINVAL; return -1; }   /* g_ready but name malformed */
    return real_open(p, oflag | O_CLOEXEC | O_NOFOLLOW, mode);
}

int shm_unlink(const char *name) {
    /* S2A_SHM_DIR unset: forward to the real glibc shm_unlink — zero intervention. */
    pthread_once(&g_once, init_dir);
    if (!g_ready) {
        static int (*real_shm_unlink)(const char *);
        if (!real_shm_unlink) {
            real_shm_unlink = (int (*)(const char *))dlsym(RTLD_NEXT, "shm_unlink");
            if (!real_shm_unlink) { errno = ENOSYS; return -1; }
        }
        return real_shm_unlink(name);
    }
    static int (*real_unlink)(const char *);
    if (!real_unlink) {
        real_unlink = (int (*)(const char *))dlsym(RTLD_NEXT, "unlink");
        if (!real_unlink) { errno = ENOSYS; return -1; }
    }
    const char *r = remap_name(name, 0);
    if (!r) { errno = EINVAL; return -1; }   /* g_ready but name malformed */
    return real_unlink(r);
}
