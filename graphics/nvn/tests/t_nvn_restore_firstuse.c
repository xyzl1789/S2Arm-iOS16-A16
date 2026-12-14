// #2316（12-03，D-48G4）：快照恢复的局，键表原样载回（prog_keys_t 的 ok 位已置，s2a_hle_pk_load），首用取键（prog_key）不再走「首用补登记」，
//   宿主的首遇现编待编表却不在快照里 → 恢复后用到的、库里没有的着色器整支画不出（恢复局 118 / 248 条 not in the shader map，正常局 0 条）。
//   判据同 t_nvn_late_key：dm_shader_miss 认出阶段就把 <键>.ctl / .code 存进 DM_NVN_SHDUMP 目录，「目录里出现这个键的 .ctl」= 登记入口被调到了。
//   做法：父进程在固定地址摆好程序对象 / 控制段 / 代码区，SetShaders + 首用取键（登记），存键表（s2a_hle_pk_save）并把这块内存原样存盘（= 快照里的客体内存）；
//   再 exec 自己当「恢复后的新进程」：同一固定地址读回这块内存、载回键表（s2a_hle_pk_load）、换一个空的 DM_NVN_SHDUMP 目录，首用取键。
//   这个夹具的代码区不在内存池，走「首用才算键」：控制段指针是宿主自持的副本（ctl_intern，快照经 s2a_snap_handout_blob 一并还原）。
//   子进程两种：restored = 自持副本已还原（指针改回内容相同的控制段）；garbage = 指针指向可读、内容全零的内存（失效指针恰好落在新进程映射着的地方）。
//   期望手写：restored ① 首用取键 → 目录里出现 <键>.ctl（0x880 字节）与 .code（64 字节）；② 再取一次不再登记；③ 键与父进程相同。
//   garbage ④ 不登记（目录为空）、不崩，再取一次仍不登记。修前 restored ① 不登记（目录为空）。
#include "nvn_protos.h"
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

extern void *h_nvnBootstrapLoader(const char *name);
extern int prog_key(const void *p, unsigned stage, uint8_t key[8]);
extern int s2a_hle_pk_save(FILE *f);
extern int s2a_hle_pk_load(FILE *f);
static int bad;
#define CHECK(c, ...) do { if (!(c)) { printf("✗ "); printf(__VA_ARGS__); printf("\n"); bad++; } } while (0)

static int count_files(const char *dir) { int n = 0; DIR *d = opendir(dir); struct dirent *e; if (!d) return -1; while ((e = readdir(d))) if (e->d_name[0] != '.') n++; closedir(d); return n; }

#define BASE ((void *)0x3a0000000ull)   // 父子进程同一个固定地址（真机恢复时客体内存也回到同一地址，键表按程序对象地址取）
typedef struct { union { NVNprogram p; char raw[256]; } prog; uint8_t ctl[0x880]; uint8_t code[64]; } fixture;

static fixture *lay(void) {   // 固定地址摆同样的字节（Switch 1 控制段：自报长度 0x880 在 +0x20、代码长 64 在 +0x704；代码区首字不是图形头 → 计算阶段）
    fixture *x = mmap(BASE, 0x4000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0);
    if (x == MAP_FAILED) { perror("mmap"); exit(1); }
    memset(x, 0, sizeof *x);
    uint32_t nctl = 0x880, ncode = 64; memcpy(x->ctl + 0x20, &nctl, 4); memcpy(x->ctl + 0x704, &ncode, 4);
    for (int i = 0; i < 64; i++) x->code[i] = (uint8_t)(i * 11 + 3);
    return x;
}

static int child(const char *mode, const char *keys, const char *mem, const char *want) {   // 恢复后的新进程
    char dir[] = "/tmp/t_nvn_restore_c.XXXXXX"; if (!mkdtemp(dir)) { perror("mkdtemp"); return 1; }
    setenv("DM_NVN_SHDUMP", dir, 1); unsetenv("DM_MSL_FALLBACK"); unsetenv("DM_PSO_USER");
    fixture *x = lay();
    FILE *m = fopen(mem, "rb"); CHECK(m && fread(x, sizeof *x, 1, m) == 1, "读回客体内存失败"); if (m) fclose(m);
    // 程序对象里控制段指针的位置：紧挨着代码区地址那个字之后（NVNshaderData {data, control}）
    uint64_t want_code = (uint64_t)(uintptr_t)x->code; int slot = -1;
    for (int o = 0; o + 16 <= (int)sizeof x->prog.raw; o += 8) { uint64_t w; memcpy(&w, x->prog.raw + o, 8); if (w == want_code) { slot = o + 8; break; } }
    CHECK(slot >= 0, "程序对象里找不到代码区指针");
    static uint8_t zeros[0x2000];
    uint64_t ctlp = !strcmp(mode, "garbage") ? (uint64_t)(uintptr_t)zeros : (uint64_t)(uintptr_t)x->ctl;
    if (slot >= 0) memcpy(x->prog.raw + slot, &ctlp, 8);
    FILE *f = fopen(keys, "rb"); CHECK(f && s2a_hle_pk_load(f) >= 1, "载回键表失败"); if (f) fclose(f);
    CHECK(count_files(dir) == 0, "载回键表后、首用之前目录应为空，实际 %d 个", count_files(dir));
    uint8_t key[8]; CHECK(prog_key(&x->prog.p, 0, key) == 1, "恢复后 prog_key 没给出键");
    char hx[17]; for (int i = 0; i < 8; i++) snprintf(hx + 2 * i, 3, "%02x", key[i]);
    CHECK(!strcmp(hx, want), "③ 恢复后的键 %s 与恢复前 %s 不同", hx, want);
    if (!strcmp(mode, "garbage")) {
        CHECK(count_files(dir) == 0, "④ 控制段指针指向别的内容：不该登记，目录里却有 %d 个文件", count_files(dir));
        uint8_t k3[8]; prog_key(&x->prog.p, 0, k3);
        CHECK(count_files(dir) == 0, "④ 再取一次也不该登记（%d 个文件）", count_files(dir));
        char c2[600]; snprintf(c2, sizeof c2, "rm -rf '%s'", dir); system(c2);
        printf("%s t_nvn_restore_firstuse（garbage）：控制段不是那份字节时不补登记、不崩 → %s\n", bad ? "✗" : "✓", bad ? "有不符合项" : "通过");
        return bad != 0;
    }
    char path[512]; struct stat st;
    snprintf(path, sizeof path, "%s/%s.ctl", dir, hx); int have_ctl = !stat(path, &st) && st.st_size == 0x880;
    snprintf(path, sizeof path, "%s/%s.code", dir, hx); int have_code = !stat(path, &st) && st.st_size == 64;
    CHECK(have_ctl && have_code, "① 恢复后首用取键 %s 没交给首遇现编登记（.ctl %s、.code %s）", hx, have_ctl ? "有" : "无", have_code ? "有" : "无");
    int before = count_files(dir); uint8_t k2[8]; prog_key(&x->prog.p, 0, k2);
    CHECK(count_files(dir) == before, "② 再取一次不该再登记（文件 %d → %d）", before, count_files(dir));
    char cmd[600]; snprintf(cmd, sizeof cmd, "rm -rf '%s'", dir); system(cmd);
    printf("%s t_nvn_restore_firstuse：快照恢复后首用的着色器补登记首遇现编 → %s\n", bad ? "✗" : "✓", bad ? "有不符合项" : "通过");
    return bad != 0;
}

int main(int argc, char **argv) {
    if (argc == 6 && !strcmp(argv[1], "child")) return child(argv[2], argv[3], argv[4], argv[5]);
    char dir[] = "/tmp/t_nvn_restore_p.XXXXXX"; if (!mkdtemp(dir)) { perror("mkdtemp"); return 1; }
    setenv("DM_NVN_SHDUMP", dir, 1); unsetenv("DM_MSL_FALLBACK"); unsetenv("DM_PSO_USER");
    NVNT_nvnProgramSetShaders set = (NVNT_nvnProgramSetShaders)h_nvnBootstrapLoader("nvnProgramSetShaders");
    if (!set) { printf("✗ 找不到 nvnProgramSetShaders\n"); return 1; }
    fixture *x = lay();
    NVNshaderData sd = { (NVNbufferAddress)(uintptr_t)x->code, x->ctl };
    CHECK(set(&x->prog.p, 1, &sd), "SetShaders 返回失败");
    uint8_t key[8]; CHECK(prog_key(&x->prog.p, 0, key) == 1, "恢复前 prog_key 没给出键");
    char hx[17]; for (int i = 0; i < 8; i++) snprintf(hx + 2 * i, 3, "%02x", key[i]);
    char keys[600]; snprintf(keys, sizeof keys, "%s/progkeys.bin", dir);
    FILE *f = fopen(keys, "wb"); CHECK(f && s2a_hle_pk_save(f) >= 1, "存键表失败"); if (f) fclose(f);
    char mem[600]; snprintf(mem, sizeof mem, "%s/guest.bin", dir);
    FILE *m = fopen(mem, "wb"); CHECK(m && fwrite(x, sizeof *x, 1, m) == 1, "存客体内存失败"); if (m) fclose(m);
    char cmd[1200];
    for (int i = 0; i < 2; i++) {
        const char *mode = i ? "garbage" : "restored";
        snprintf(cmd, sizeof cmd, "'%s' child %s '%s' '%s' %s", argv[0], mode, keys, mem, hx);
        int rc = system(cmd);
        CHECK(rc == 0, "恢复后的新进程（%s）有不符合项（见上）", mode);
    }
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", dir); system(cmd);
    return bad != 0;
}
