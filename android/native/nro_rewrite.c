// 安卓运行时现场改写 NRO 与它的缓存（口径见 runtime/include/s2a_nro_rt.h）
#include "../../runtime/include/s2a_nro_rt.h"
#include "nro_nso.h"
#include "native.h"
#include "rewriter.h"
#include "../../runtime/src/s2a_sha256.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifndef S2A_REWRITER_ID
#error "S2A_REWRITER_ID（改写器源码指纹，构建时算）没给：缓存目录分不开新旧改写器"
#endif
#define RT_ABI "android-sp-safe-v1"   // 与 loader.c / module.c 认的 REWRITE_ABI 同一个；改写器出 below-sp 的产物不收
#define RT_MOD "nro"                  // 改写器的模块名（只决定产物文件名）
static const char *const k_products[3] = {"patched.bin", "fixups.tsv", "gates.tsv"};
// 安卓许可标记（android/verify-apk.py LICENSE_MARKERS）：库里链了改写器（Capstone / LZ4）就必须带这两份许可
__attribute__((used, retain)) static const char k_rewriter_license_marker[] = "S2ARM_REWRITER_capstone_lz4";

const char *s2a_android_gpu_driver_files_dir(void);   // bridge.cpp：本 App 的 files 目录（外壳每次装载运行库后由 configureGpuDriver 设）
static pthread_mutex_t g_build_mu = PTHREAD_MUTEX_INITIALIZER;   // 同一时刻只做一份：两条 LoadNro 同时要同一份时后到的直接命中
static atomic_uint g_tmp_seq;
// 刚现场改写好的那份（g_just_mu 护着；s2a_nro_rt_build 写、s2a_nro_rt_find 读）：ro 服务紧接着再调 NroMap 时缓存命中是这次改写的结果，不再另打「命中缓存」行（每次装只一行）
static uint8_t g_just_built[32]; static int g_just_built_set; static pthread_mutex_t g_just_mu = PTHREAD_MUTEX_INITIALIZER;

static void hex32(const uint8_t sha[32], char out[65]) { s2a_sha256_hex(sha, out); }
static void sha_of(const void *p, size_t n, uint8_t out[32]) { s2a_sha256 c; s2a_sha256_init(&c); s2a_sha256_update(&c, p, n); s2a_sha256_final(&c, out); }
static long ms_since(const struct timespec *t0) {
    struct timespec t1; clock_gettime(CLOCK_MONOTONIC, &t1);
    return (long)((t1.tv_sec - t0->tv_sec) * 1000 + (t1.tv_nsec - t0->tv_nsec) / 1000000);
}

static int cache_root(char *out, size_t n) {
    const char *files = s2a_android_gpu_driver_files_dir();
    if (!files || files[0] != '/') return ENOTDIR;
    return snprintf(out, n, "%s/nro_rewrite/%s-%s", files, RT_ABI, S2A_REWRITER_ID) >= (int)n ? ENAMETOOLONG : 0;
}
static int entry_dir(const uint8_t sha[32], char *out, size_t n) {
    char root[900], hex[65]; int e = cache_root(root, sizeof root); if (e) return e;
    hex32(sha, hex);
    return snprintf(out, n, "%s/%s", root, hex) >= (int)n ? ENAMETOOLONG : 0;
}
static int mkdirs(const char *path) {   // 逐级建（files 目录本身一定在）
    char p[1024]; if (snprintf(p, sizeof p, "%s", path) >= (int)sizeof p) return ENAMETOOLONG;
    for (char *s = p + 1; *s; s++) if (*s == '/') { *s = 0; if (mkdir(p, 0700) && errno != EEXIST) return errno; *s = '/'; }
    return mkdir(p, 0700) && errno != EEXIST ? errno : 0;
}
static void remove_dir(const char *dir) {   // 缓存目录只有一层文件
    DIR *d = opendir(dir); if (!d) return;
    struct dirent *x; char p[1200];
    while ((x = readdir(d))) { if (!strcmp(x->d_name, ".") || !strcmp(x->d_name, "..")) continue; snprintf(p, sizeof p, "%s/%s", dir, x->d_name); unlink(p); }
    closedir(d); rmdir(dir);
}
static int read_file(const char *path, uint8_t **out, size_t *n) {
    *out = NULL; *n = 0;
    int fd = open(path, O_RDONLY | O_CLOEXEC); if (fd < 0) return errno;
    struct stat st; if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size < 0) { int e = errno ? errno : EINVAL; close(fd); return e; }
    size_t len = (size_t)st.st_size, at = 0; uint8_t *b = malloc(len ? len : 1);
    if (!b) { close(fd); return ENOMEM; }
    while (at < len) { ssize_t r = read(fd, b + at, len - at); if (r <= 0) { if (r < 0 && errno == EINTR) continue; free(b); close(fd); return EIO; } at += (size_t)r; }
    close(fd); *out = b; *n = len; return 0;
}
static int write_file(const char *path, const void *p, size_t n) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600); if (fd < 0) return errno;
    size_t at = 0; while (at < n) { ssize_t w = write(fd, (const uint8_t *)p + at, n - at); if (w <= 0) { if (w < 0 && errno == EINTR) continue; close(fd); return EIO; } at += (size_t)w; }
    int e = fsync(fd) ? errno : 0; if (close(fd) && !e) e = errno; return e;
}

// entry.tsv：一行一项「键<TAB>值」
struct entry { char source[65], abi[64], rewriter[64], hash[3][65]; uint64_t size, bss; };
static int entry_read(const char *dir, struct entry *e) {
    char p[1200]; snprintf(p, sizeof p, "%s/entry.tsv", dir);
    FILE *f = fopen(p, "r"); if (!f) return errno == ENOENT ? ENOENT : EIO;
    memset(e, 0, sizeof *e); char line[256], k[32], v[100]; unsigned seen = 0;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "%31[^\t]\t%99s", k, v) != 2) continue;
        if (!strcmp(k, "source_sha256")) { snprintf(e->source, sizeof e->source, "%s", v); seen |= 1; }
        else if (!strcmp(k, "nro_size")) { e->size = strtoull(v, NULL, 16); seen |= 2; }
        else if (!strcmp(k, "bss")) { e->bss = strtoull(v, NULL, 16); seen |= 4; }
        else if (!strcmp(k, "abi")) { snprintf(e->abi, sizeof e->abi, "%s", v); seen |= 8; }
        else if (!strcmp(k, "rewriter")) { snprintf(e->rewriter, sizeof e->rewriter, "%s", v); seen |= 16; }
        else for (int i = 0; i < 3; i++) if (!strcmp(k, k_products[i])) { snprintf(e->hash[i], sizeof e->hash[i], "%s", v); seen |= 32u << i; }
    }
    fclose(f);
    return seen == 0xff ? 0 : EBADMSG;
}
// 读一份产物并核 SHA-256 = want（64 位小写十六进制）
static int product_read(const char *dir, int i, const char *want, uint8_t **out, size_t *n) {
    char p[1200]; snprintf(p, sizeof p, "%s/" RT_MOD ".%s", dir, k_products[i]);
    int e = read_file(p, out, n); if (e) return e == ENOENT ? EBADMSG : e;
    uint8_t d[32]; char h[65]; sha_of(*out, *n, d); hex32(d, h);
    if (strcmp(h, want)) { free(*out); *out = NULL; return EBADMSG; }
    return 0;
}
// 整条核对：entry.tsv 与这次要装的对得上、三份产物摘要都对。原因写进 why
static int entry_check(const char *dir, const uint8_t sha[32], uint64_t size, uint64_t bss, struct entry *e, char *why, size_t wn) {
    char hex[65]; hex32(sha, hex); memset(e, 0, sizeof *e);
    int r = entry_read(dir, e);
    if (r == ENOENT) { struct stat st; if (stat(dir, &st)) return ENOENT; snprintf(why, wn, "没有 entry.tsv"); return EBADMSG; }
    if (r) { snprintf(why, wn, "entry.tsv 缺项或读不了（%d）", r); return EBADMSG; }
    if (strcmp(e->source, hex)) { snprintf(why, wn, "来源 SHA-256 %.8s… 不是 %.8s…", e->source, hex); return EBADMSG; }
    if (e->size != size || e->bss != bss) { snprintf(why, wn, "大小 %#llx / bss %#llx 与要装的 %#llx / %#llx 不符", (unsigned long long)e->size, (unsigned long long)e->bss, (unsigned long long)size, (unsigned long long)bss); return EBADMSG; }
    if (strcmp(e->abi, RT_ABI) || strcmp(e->rewriter, S2A_REWRITER_ID)) { snprintf(why, wn, "改写约定 %s / 改写器 %s 不是本 App 的", e->abi, e->rewriter); return EBADMSG; }
    for (int i = 0; i < 3; i++) {
        uint8_t *b; size_t n; int x = product_read(dir, i, e->hash[i], &b, &n);
        if (x) { snprintf(why, wn, "%s 读不了或摘要不符（%d）", k_products[i], x); return EBADMSG; }
        free(b);
    }
    return 0;
}

int s2a_nro_rt_find(const uint8_t sha[32], uint64_t size, uint64_t bss) {
    char dir[1024], why[200]; struct entry e;
    int r = entry_dir(sha, dir, sizeof dir); if (r) return ENOTDIR;
    r = entry_check(dir, sha, size, bss, &e, why, sizeof why);
    if (r == EBADMSG) {
        LOG("【红】nn::ro 现场改写缓存 NRO %.8s…：%s，整份删掉重做（%s）", e.source[0] ? e.source : "?", why, dir);
        remove_dir(dir);
    } else if (!r) {
        pthread_mutex_lock(&g_just_mu);
        int just = g_just_built_set && !memcmp(g_just_built, sha, 32); if (just) g_just_built_set = 0;
        pthread_mutex_unlock(&g_just_mu);
        if (!just) LOG("nn::ro 现场改写 NRO %.8s…（%#llx 字节）：命中缓存，改写 0 ms（%s）", e.source, (unsigned long long)size, dir);
    }
    return r;
}

int s2a_nro_rt_read(const uint8_t sha[32], const char *suffix, struct s2a_loader_blob *out) {
    *out = (struct s2a_loader_blob){0};
    int i = -1; for (int k = 0; k < 3; k++) if (suffix && !strcmp(suffix, k_products[k])) i = k;
    if (i < 0) return EINVAL;
    char dir[1024]; struct entry e; int r = entry_dir(sha, dir, sizeof dir); if (r) return r;
    if ((r = entry_read(dir, &e))) return r == ENOENT ? ENOENT : EIO;
    uint8_t *b; size_t n; r = product_read(dir, i, e.hash[i], &b, &n);
    if (r) { LOG("【红】nn::ro 现场改写缓存 %s/" RT_MOD ".%s 读不了或摘要不符（%d）：这次装不上，下次起局重做", dir, suffix, r); remove_dir(dir); return EIO; }
    *out = (struct s2a_loader_blob){.bytes = b, .length = n, .lease = b};
    return 0;
}

// 产物的 fixups 表头：TARGET android、REWRITE_ABI 安全栈约定各恰好一行（LOAD_BIAS 由映射器 android/native/module.c 认、校验）
static int fixups_ok(const uint8_t *p, size_t n) {
    int target = 0, abi = 0; size_t at = 0;
    while (at < n) {
        const uint8_t *nl = memchr(p + at, '\n', n - at); size_t len = nl ? (size_t)(nl - (p + at)) : n - at;
        char l[256]; if (len < sizeof l) { memcpy(l, p + at, len); l[len] = 0;
            if (!strcmp(l, "# TARGET\tandroid")) target++;
            else if (!strncmp(l, "# TARGET\t", 9)) return 0;
            else if (!strcmp(l, "# REWRITE_ABI\t" RT_ABI)) abi++;
            else if (!strncmp(l, "# REWRITE_ABI\t", 14)) return 0; }
        at += len + 1;
    }
    return target == 1 && abi == 1;
}

int s2a_nro_rt_build(const uint8_t sha[32], const uint8_t *nro, uint64_t size) {
    char hex[65]; hex32(sha, hex);
    uint8_t got[32]; sha_of(nro, (size_t)size, got);
    if (memcmp(got, sha, 32)) { LOG("【红】nn::ro 现场改写 NRO %.8s…：交来的字节 SHA-256 与登记哈希不符，不做", hex); return EBADMSG; }
    uint8_t *nso = NULL; size_t nso_n = 0; uint64_t bss = 0; char err[200];
    int r = s2a_nro_to_nso(nro, (size_t)size, &nso, &nso_n, &bss, err, sizeof err);
    if (r) { LOG("【红】nn::ro 现场改写 NRO %.8s…（%#llx 字节）：转 NSO 失败：%s", hex, (unsigned long long)size, r == EINVAL ? err : strerror(r)); return r; }
    char root[900], dir[1024], tmp[1100], p[1200];
    pthread_mutex_lock(&g_build_mu);
    if ((r = cache_root(root, sizeof root)) || (r = entry_dir(sha, dir, sizeof dir))) {
        LOG("【红】nn::ro 现场改写 NRO %.8s…：取不到 App 私有目录（%d），做不了", hex, r); goto out;
    }
    if (!s2a_nro_rt_find(sha, size, bss)) goto out;   // 已有完好的（别的线程刚做好 / 上次做好）
    if ((r = mkdirs(root))) { LOG("【红】nn::ro 现场改写 NRO %.8s…：建缓存目录 %s 失败：%s", hex, root, strerror(r)); goto out; }
    snprintf(tmp, sizeof tmp, "%s/.tmp-%d-%u", root, (int)getpid(), atomic_fetch_add(&g_tmp_seq, 1));
    remove_dir(tmp);
    if (mkdir(tmp, 0700)) { r = errno; LOG("【红】nn::ro 现场改写 NRO %.8s…：建临时目录 %s 失败：%s", hex, tmp, strerror(r)); goto out; }
    snprintf(p, sizeof p, "%s/" RT_MOD ".nso", tmp);
    if ((r = write_file(p, nso, nso_n))) { LOG("【红】nn::ro 现场改写 NRO %.8s…：写 NSO 失败：%s", hex, strerror(r)); goto fail; }
    char logp[1200]; snprintf(logp, sizeof logp, "%s/rewrite.log", tmp);
    FILE *log = fopen(logp, "w");
    // 开关与出包一致（pack/stage_rewrite.sh：S2A_TARGET=android、S2A_REWRITE_SPIN 缺省 1、SDK 地址区削减缺省开；签名跳转表 / acq / rel 取改写器缺省）
    s2a_rewrite_request req = {.input = p, .output_dir = tmp, .module = RT_MOD, .target = "android", .spin = 1};
    s2a_rewrite_options opt = {.sdk_addr_cut = 1};
    struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0);
    int rc = s2a_rewrite_files_with_options(&req, &opt, log);
    long ms = ms_since(&t0);
    if (log) fclose(log);
    unlink(p);
    char pb[1200]; struct stat st; snprintf(pb, sizeof pb, "%s/" RT_MOD ".patched.bin", tmp);
    if (rc && !(rc == 3 && !stat(pb, &st))) {   // 同出包补件（pack/jobs/rewrite_refresh.py add_kept_nros）：缺口但出了映像照用，别的都算失败
        LOG("【红】nn::ro 现场改写 NRO %.8s…（%#llx 字节）：改写器退出 %d（%ld ms），这次装不上；改写日志 %s", hex, (unsigned long long)size, rc, ms, logp);
        r = EIO; goto keep_log;
    }
    if (rc == 3) LOG("【黄】nn::ro 现场改写 NRO %.8s…：改写器报缺口、照出包口径降级继续（缺口表 %s/" RT_MOD ".gaps.tsv）", hex, tmp);
    FILE *ef; char hashes[3][65];
    for (int i = 0; i < 3; i++) {
        uint8_t *b; size_t n; snprintf(p, sizeof p, "%s/" RT_MOD ".%s", tmp, k_products[i]);
        if ((r = read_file(p, &b, &n))) { LOG("【红】nn::ro 现场改写 NRO %.8s…：改写器没出 %s（%s）", hex, k_products[i], strerror(r)); goto keep_log; }
        if (i == 1 && !fixups_ok(b, n)) { free(b); r = EBADMSG; LOG("【红】nn::ro 现场改写 NRO %.8s…：产物表头不是 TARGET android / REWRITE_ABI " RT_ABI "，不收", hex); goto keep_log; }
        uint8_t d[32]; sha_of(b, n, d); hex32(d, hashes[i]); free(b);
    }
    snprintf(p, sizeof p, "%s/entry.tsv", tmp);
    if (!(ef = fopen(p, "w"))) { r = errno; LOG("【红】nn::ro 现场改写 NRO %.8s…：写 entry.tsv 失败：%s", hex, strerror(r)); goto fail; }
    fprintf(ef, "source_sha256\t%s\nnro_size\t%#llx\nbss\t%#llx\nabi\t%s\nrewriter\t%s\n", hex, (unsigned long long)size, (unsigned long long)bss, RT_ABI, S2A_REWRITER_ID);
    for (int i = 0; i < 3; i++) fprintf(ef, "%s\t%s\n", k_products[i], hashes[i]);
    if (fflush(ef) || fsync(fileno(ef))) { r = EIO; fclose(ef); LOG("【红】nn::ro 现场改写 NRO %.8s…：写 entry.tsv 失败", hex); goto fail; }
    fclose(ef);
    remove_dir(dir);   // 残留（上次坏了没删干净）让位
    if (rename(tmp, dir)) { r = errno; LOG("【红】nn::ro 现场改写 NRO %.8s…：产物换进缓存 %s 失败：%s", hex, dir, strerror(r)); goto fail; }
    LOG("nn::ro 现场改写 NRO %.8s…（%#llx 字节）：缓存未命中，改写 %ld ms，产物进缓存 %s", hex, (unsigned long long)size, ms, dir);
    pthread_mutex_lock(&g_just_mu); memcpy(g_just_built, sha, 32); g_just_built_set = 1; pthread_mutex_unlock(&g_just_mu);
    r = 0; goto out;
keep_log:   // 失败现场留日志（缓存根下 .tmp-*，不当缓存用；同一份下次重做时新开一个）
    snprintf(p, sizeof p, "%s/" RT_MOD ".nso", tmp); unlink(p);
    goto out;
fail:
    remove_dir(tmp);
out:
    pthread_mutex_unlock(&g_build_mu);
    free(nso);
    return r;
}
