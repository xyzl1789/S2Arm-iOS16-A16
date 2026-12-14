// Count actual system calls made by the reader. All file and VM operations run on the host.
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static _Atomic unsigned opens, stats, maps, unmaps, unsafe_maps;
static int counted_open(const char *path, int flags) {
    ++opens;
    return open(path, flags);
}
static int counted_stat(int fd, struct stat *st) {
    ++stats;
    return fstat(fd, st);
}
static void *counted_map(void *addr, size_t len, int prot, int flags, int fd, off_t off) {
    void *p = mmap(addr, len, prot, flags, fd, off);
    if (p != MAP_FAILED) {
        ++maps;
        if (prot != PROT_READ || !(flags & MAP_PRIVATE)) ++unsafe_maps;
    }
    return p;
}
static int counted_unmap(void *addr, size_t len) {
    int rc = munmap(addr, len);
    if (rc == 0) ++unmaps;
    return rc;
}
#define open counted_open
#define fstat(fd, st) counted_stat(fd, st)
#define mmap counted_map
#define munmap counted_unmap
#include "../native/direct/libpack_vk.c"
#undef open
#undef fstat
#undef mmap
#undef munmap

static const uint8_t key[8] = {0, 0, 0, 0, 0, 0, 0, 1};
static int read_kind(const struct s2a_libpack *pack, unsigned kind, int expected, const char *value) {
    char why[160] = "";
    uint8_t *bytes = NULL;
    size_t len = 0;
    int rc = s2a_libpack_get(pack, key, kind, &bytes, &len, why, sizeof why);
    int ok = rc == expected;
    if (expected == S2A_LIBPACK_HIT) {
        ok = ok && bytes && len == strlen(value) && !memcmp(bytes, value, len);
        if (bytes && len) bytes[0] ^= 255;  // the returned allocation belongs to this reader
    } else {
        ok = ok && !bytes && !len && (expected == S2A_LIBPACK_MISS || why[0]);
    }
    free(bytes);
    if (!ok) fprintf(stderr, "kind %u: got %d (%s), expected %d\n", kind, rc, why, expected);
    return ok;
}

static void *read_records(void *pack) {
    for (unsigned i = 0; i < 512; ++i) {
        if (!read_kind(pack, 1, S2A_LIBPACK_HIT, "ABC") || !read_kind(pack, 2, S2A_LIBPACK_HIT, "xyz")) return pack;
    }
    return NULL;
}

int main(int argc, char **argv) {
    if (argc < 2) return 1;
    struct s2a_libpack *lp = NULL;
    if (s2a_libpack_open(&lp, argv[1]) != 1) return 1;
    unsigned o = opens, s = stats, m = maps, u = unmaps;
    if (argc == 3) {
        struct timespec t0, t1;
        clock_gettime(CLOCK_MONOTONIC, &t0);
        for (int i = 0; i < 10000; ++i) if (!read_kind(lp, 1, S2A_LIBPACK_HIT, "ABC")) return 1;
        clock_gettime(CLOCK_MONOTONIC, &t1);
        printf("%.1f ns/get\n", ((t1.tv_sec - t0.tv_sec) * 1e9 + t1.tv_nsec - t0.tv_nsec) / 10000);
        s2a_libpack_close(lp);
        return 0;
    }
    pthread_t threads[4];
    for (unsigned i = 0; i < 4; ++i) if (pthread_create(&threads[i], NULL, read_records, lp)) return 1;
    for (unsigned i = 0; i < 4; ++i) {
        void *failed;
        if (pthread_join(threads[i], &failed) || failed) return 1;
    }
    printf("4096 record reads: open=%u stat=%u mmap=%u munmap=%u\n", opens-o, stats-s, maps-m, unmaps-u);
    int ok = opens == o && stats - s == 4096 && maps == m && unmaps == u;
    if (!ok) fputs("FAIL: healthy record reads must reuse the open shard mappings\n", stderr);
    ok &= read_kind(lp, 3, S2A_LIBPACK_REJECT, NULL);  // missing shard
    ok &= read_kind(lp, 4, S2A_LIBPACK_REJECT, NULL);  // wrong-sized shard
    ok &= read_kind(lp, 5, S2A_LIBPACK_REJECT, NULL);  // crosses EOF
    ok &= read_kind(lp, 6, S2A_LIBPACK_REJECT, NULL);  // shard outside table
    ok &= read_kind(lp, 7, S2A_LIBPACK_HIT, "");      // empty record at EOF
    ok &= read_kind(lp, 8, S2A_LIBPACK_REJECT, NULL);  // off+len wraps
    ok &= read_kind(lp, 9, S2A_LIBPACK_MISS, NULL);
    char pending[1024], ready[1024];
    if (snprintf(pending, sizeof pending, "%s/lib.002.pending", argv[1]) >= (int)sizeof pending ||
        snprintf(ready, sizeof ready, "%s/lib.002.pak", argv[1]) >= (int)sizeof ready ||
        rename(pending, ready)) return 1;
    ok &= read_kind(lp, 3, S2A_LIBPACK_HIT, "r");  // same handle can still read a newly available shard
    uint8_t *copy = NULL;
    size_t len = 0;
    ok &= s2a_libpack_get(lp, key, 1, &copy, &len, NULL, 0) == S2A_LIBPACK_HIT;
    s2a_libpack_close(lp);
    ok &= copy && len == 3 && !memcmp(copy, "ABC", 3);
    free(copy);
    if (maps != unmaps || unsafe_maps) {
        fprintf(stderr, "FAIL: maps=%u unmaps=%u unsafe=%u\n", (unsigned)maps, (unsigned)unmaps, (unsigned)unsafe_maps);
        ok = 0;
    }
    return !ok;
}
