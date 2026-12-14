// 逐笔抓帧读回写盘（rp_draw.c cap_tex → cap_done）：窗口里画一笔 16×8 RGBA8，读回文件的字节数必须是 16×8×4 = 512，
//   清单行记「已抓」。12-01 #220 把 j->bytes 的赋值挤进了行尾注释，此后设备上读回全写 0 字节。
// 编译与链接同 t_nvn_replay（重命名它的 main 与几个替身后 include）。
#define _DARWIN_C_SOURCE 1
#define main replay_main
#define nvn_plat_flag base_plat_flag
#define nvn_plat_dir base_plat_dir
#define nvn_gpu_tex_info_get base_tex_info_get
#include "t_nvn_replay.c"
#undef main
#undef nvn_plat_flag
#undef nvn_plat_dir
#undef nvn_gpu_tex_info_get
#include <dirent.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/stat.h>
static char g_dir[256];
int nvn_plat_flag(const char *n, int d) { return !strcmp(n, "nvk_capture_frame") ? 5 : !strcmp(n, "nvk_capture_max") ? 8 : base_plat_flag(n, d); }
const char *nvn_plat_dir(int which) { (void)which; return g_dir; }
void nvn_gpu_tex_info_get(nvn_gpu_tex t, nvn_gpu_tex_info *out) { memset(out, 0, sizeof *out); if (!t) return; out->w = t->d.d.width; out->h = t->d.d.height; out->nvn_format = (uint32_t)t->d.d.format; out->samples = 1; out->depth = 1; }
void rp_capture_on_present(uint64_t shown);
int main(void) {
    int fails = 0;
    snprintf(g_dir, sizeof g_dir, "%s", "/tmp/t_cap_bytes_XXXXXX"); if (!mkdtemp(g_dir)) return 2;
    pass_fresh(); g_buf_cpu_auto = 1;
    tex_t t = mk_tex(9101, 0x10000, NVN_FORMAT_RGBA8, 16, 8, 1, 0);
    rp_capture_on_present(5);   // 第 5 帧上屏后：从第 6 帧起抓 1 帧
    stream s = {0}; q_env(&s); put_set_rt(&s, &t, NULL); q_draw(&s); end(&s); submit1(&s);
    fake_complete(NVN_GPU_DONE_OK); fake_complete(NVN_GPU_DONE_OK);
    int nraw = 0, good = 0; long sz = -1;
    DIR *d = opendir(g_dir); struct dirent *e;
    while (d && (e = readdir(d))) {
        char p[600]; snprintf(p, sizeof p, "%s/%s", g_dir, e->d_name); struct stat st;
        if (strstr(e->d_name, ".raw") && !stat(p, &st)) { nraw++; sz = (long)st.st_size; good += st.st_size == 16 * 8 * 4; }
        if (e->d_name[0] != '.') unlink(p);
    }
    if (d) closedir(d); rmdir(g_dir);
    printf("读回文件 %d 个，大小 %ld（期望 512）\n", nraw, sz);
    if (nraw < 1) { printf("红：没写出读回文件\n"); fails++; }
    if (good != nraw) { printf("红：读回文件字节数不对\n"); fails++; }
    pass_fresh();
    printf("t_cap_bytes：%d 红\n", fails);
    printf("%s t_cap_bytes：%s\n", fails ? "✗" : "✓", fails ? "有不通" : "全过");
    return fails != 0;
}
