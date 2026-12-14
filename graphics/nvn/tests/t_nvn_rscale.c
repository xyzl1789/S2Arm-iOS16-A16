// 回放核心内部分辨率（graphics/nvn/replay/rp_rscale.h / rp_rscale.inc）的宿主单测：与 t_nvn_replay.c 共用同一份替身（重命名它的 main 后 include）。
// 开关按进程只读一次（各文件各自缓存），所以一个进程只跑一种模式：
//   t_nvn_rscale off     两个开关都关：通道 / 存储 / 缩放拷贝 / 日志与没有内部分辨率时一样
//   t_nvn_rscale report  只报告：比例照旧 1、不换存储、不发缩放拷贝；候选与「会退回」各打一行
//   t_nvn_rscale 50      按 50% 缩：同一遍的颜色与深度一起缩、通道尺寸是存储尺寸；读回退回原尺寸并带回内容；同遍附件退回后全遍原尺寸
// 期望值都由用例自己写下的输入直接得出（640x360 的目标，50% → 320x180），经替身记下的通道描述 / 建图描述 / 缩放拷贝核对。
#define main replay_fixture_main
#define nvn_plat_flag fixture_plat_flag
#define nvn_plat_log fixture_plat_log
#define nvn_gpu_format_caps fixture_format_caps
#include "t_nvn_replay.c"
#undef nvn_gpu_format_caps
#undef nvn_plat_log
#undef nvn_plat_flag
#undef main
#include <stdio.h>

static int g_rs_pct_flag = 100, g_rs_rep_flag;
int nvn_plat_flag(const char *name, int dflt) {
    if (!strcmp(name, "nvk_res_scale")) return g_rs_pct_flag;
    if (!strcmp(name, "nvk_res_scale_report")) return g_rs_rep_flag;
    return fixture_plat_flag(name, dflt);
}
static int g_rs_cand_ok, g_rs_cand_no, g_rs_back_lines, g_rs_lines;
void nvn_plat_log(int level, const char *cls, const char *text) {
    if (cls && !strcmp(cls, "rscale")) {
        g_rs_lines++;
        if (strstr(text, "内部分辨率 候选") && strstr(text, "：可缩")) g_rs_cand_ok++;
        if (strstr(text, "内部分辨率 候选") && strstr(text, "：不缩")) g_rs_cand_no++;
        if (strstr(text, "内部分辨率 退回")) g_rs_back_lines++;
    }
    fixture_plat_log(level, cls, text);
}
// 替身设备：这两种颜色格式做得了缩放拷贝（真后端按 vkCmdBlitImage 的格式特性给 NVN_GPU_FMT_BLIT）
uint32_t nvn_gpu_format_caps(uint32_t f) {
    uint32_t c = fixture_format_caps(f);
    if (f == NVN_FORMAT_RGBA8 || f == NVN_FORMAT_RGBA16F) c |= NVN_GPU_FMT_SAMPLE | NVN_GPU_FMT_RENDER | NVN_GPU_FMT_FILTER | NVN_GPU_FMT_BLIT;
    return c;
}

#include "rp_rscale.h"   // 放在替身的 nvn_plat_flag 之后：头里的内联函数要看得到它的声明

// 纯换算：⌈v·s⌉；矩形起点向下、终点向上取整
static void t_rs_math(void) {
    CHECK(rp_rs_up(400, 0.5f) == 200 && rp_rs_up(5, 0.5f) == 3 && rp_rs_up(1280, 0.67f) == 858 && rp_rs_up(720, 0.67f) == 483 && rp_rs_up(1, 0.25f) == 1);
    CHECK(rp_rs_up(1280, 1.0f) == 1280);
    int32_t x = 1, y = 1; uint32_t w = 2, h = 2; rp_rs_rect(0.5f, &x, &y, &w, &h);
    CHECK(x == 0 && y == 0 && w == 2 && h == 2);   // [1,3) × 0.5 = [0.5,1.5) → 存储像素 0、1
    x = 2; y = 4; w = 2; h = 4; rp_rs_rect(0.5f, &x, &y, &w, &h);
    CHECK(x == 1 && y == 2 && w == 1 && h == 2);
    x = 3; y = 5; w = 7; h = 9; rp_rs_rect(1.0f, &x, &y, &w, &h);
    CHECK(x == 3 && y == 5 && w == 7 && h == 9);   // 比例 1 不动
}

static const nvn_gpu_pass_desc *last_pass(void) { return g_npd >= 1 && g_npd <= 8 ? &g_pd[g_npd - 1] : NULL; }
static uint32_t view_host_w(nvn_gpu_view v) { return v && v->of ? v->of->d.host_w : 0xffffffffu; }

// 一组目标（640x360 RGBA8 颜色 + 640x360 D24S8 深度，都带可压缩标志）开一个通道；再把颜色图读回（退回原尺寸）、再开一次
static void t_rs_flow(int mode) {
    pass_fresh(); nvn_be_sub_begin();
    g_caps_extra |= NVN_GPU_CAP_BLIT_DEPTH_STENCIL;
    g_npd = 0; g_nbl = 0; g_rs_cand_ok = g_rs_cand_no = g_rs_back_lines = 0;
    tex_t col = mk_tex(5001, 0, NVN_FORMAT_RGBA8, 640, 360, 1, NVN_TEXTURE_FLAGS_COMPRESSIBLE);
    tex_t dep = mk_tex(5002, 0x100000, NVN_FORMAT_DEPTH24_STENCIL8, 640, 360, 1, NVN_TEXTURE_FLAGS_COMPRESSIBLE);
    nvn_be_reg_tex(77, &col, NULL);
    p_set_rt r; memset(&r, 0, sizeof r); r.n = 1; r.color[0] = &col; r.depth = &dep;
    rp_pass_set_rt(&g_fake_cmd, &r);
    CHECK(rp_pass_begin(&g_fake_cmd));
    const nvn_gpu_pass_desc *pd = last_pass();
    CHECK(pd != NULL);
    if (!pd) return;
    if (mode == 50) {
        CHECK(pd->w == 320 && pd->h == 180);                                          // 帧缓冲 = 存储尺寸
        CHECK(view_host_w(pd->color[0].view) == 320 && view_host_w(pd->depth.view) == 320);
        CHECK(rp_pass_rscale() == 0.5f);
        CHECK(g_nbl == 1 && g_bl[0].sr.width == 640 && g_bl[0].dr.width == 320 && g_bl[0].linear == 0);   // 深度带内容缩过去（最近点）；颜色待清零，不拷
        CHECK(pd->color[0].load == NVN_GPU_LOAD_CLEAR);                               // 待清零照旧交给通道的清除载入
        CHECK(rp_rs_live() == 2 && rp_rs_state_id(77) == 2);
    } else {
        CHECK(pd->w == 640 && pd->h == 360);
        CHECK(view_host_w(pd->color[0].view) == 0 && view_host_w(pd->depth.view) == 0);
        CHECK(rp_pass_rscale() == 1.0f && g_nbl == 0);
        if (mode == 1) CHECK(rp_rs_live() == 2 && rp_rs_state_id(77) == 1 && g_rs_cand_ok == 2);   // 报告：两张都「可缩」，记成会缩
        else CHECK(g_rs_lines == 0);
    }
    rp_pass_end(&g_fake_cmd);
    // 读回（拷进缓冲那条路的入口）：退回原尺寸
    if (rp_rs_on()) rp_rs_native(&g_fake_cmd, &col, "单测：读回");
    if (mode == 50) {
        CHECK(g_nbl == 2 && g_bl[1].sr.width == 320 && g_bl[1].dr.width == 640 && g_bl[1].linear == 1);   // 颜色内容线性带回原尺寸
        CHECK(rp_rs_state_id(77) == 0 && rp_rs_live() == 1 && g_rs_back_lines == 1);
    }
    if (mode == 1) CHECK(rp_rs_state_id(77) == 0 && rp_rs_live() == 1 && g_rs_back_lines == 1 && g_nbl == 0);
    // 同一组目标再开：颜色已不缩 → 全遍原尺寸，深度也退回
    rp_pass_set_rt(&g_fake_cmd, &r);
    CHECK(rp_pass_begin(&g_fake_cmd));
    pd = last_pass();
    CHECK(pd && pd->w == 640 && pd->h == 360);
    if (pd) CHECK(view_host_w(pd->color[0].view) == 0 && view_host_w(pd->depth.view) == 0);
    if (mode == 50) CHECK(g_nbl == 3 && g_bl[2].sr.width == 320 && g_bl[2].dr.width == 640 && g_bl[2].linear == 0 && rp_rs_live() == 0 && g_rs_back_lines == 2);
    if (mode == 1) CHECK(rp_rs_live() == 0 && g_nbl == 0 && g_rs_back_lines == 2);
    if (mode == 0) CHECK(g_nbl == 0 && g_rs_lines == 0);
    rp_pass_end(&g_fake_cmd);
    nvn_be_sub_commit(); fake_complete(NVN_GPU_DONE_OK);
    nvn_be_unreg_tex_range(77, 1); nvn_be_tex_release(&col); nvn_be_tex_release(&dep);
    pass_fresh();
}

// 不可缩的附件（没有可压缩标志的颜色图）把同遍可缩的深度一起带成原尺寸
static void t_rs_partner(int mode) {
    pass_fresh(); nvn_be_sub_begin();
    g_npd = 0; g_nbl = 0; g_rs_cand_ok = g_rs_cand_no = 0;
    tex_t col = mk_tex(5101, 0, NVN_FORMAT_RGBA8, 640, 360, 1, 0);
    tex_t dep = mk_tex(5102, 0x100000, NVN_FORMAT_DEPTH24_STENCIL8, 640, 360, 1, NVN_TEXTURE_FLAGS_COMPRESSIBLE);
    p_set_rt r; memset(&r, 0, sizeof r); r.n = 1; r.color[0] = &col; r.depth = &dep;
    rp_pass_set_rt(&g_fake_cmd, &r);
    CHECK(rp_pass_begin(&g_fake_cmd));
    const nvn_gpu_pass_desc *pd = last_pass();
    CHECK(pd && pd->w == 640 && pd->h == 360);
    if (pd) CHECK(view_host_w(pd->color[0].view) == 0 && view_host_w(pd->depth.view) == 0);
    CHECK(g_nbl == 0);
    if (mode) CHECK(g_rs_cand_no == 1 && g_rs_cand_ok == 1 && rp_rs_live() == 0);   // 颜色「不缩（没有可压缩标志）」、深度本身可缩但被同遍带成不缩
    rp_pass_end(&g_fake_cmd);
    nvn_be_sub_commit(); fake_complete(NVN_GPU_DONE_OK);
    nvn_be_tex_release(&col); nvn_be_tex_release(&dep);
    pass_fresh();
}

// 小目标（数据 / 查找表类，真机 BotW 的 90x17 / 360x70 染色调色板）不缩：短边 < nvk_res_scale_min（缺省 360）或宽 < 640
static void t_rs_small(int mode) {
    pass_fresh(); nvn_be_sub_begin();
    g_npd = 0; g_nbl = 0; g_rs_cand_ok = g_rs_cand_no = 0;
    tex_t col = mk_tex(5201, 0, NVN_FORMAT_RGBA8, 360, 70, 1, NVN_TEXTURE_FLAGS_COMPRESSIBLE);
    p_set_rt r; memset(&r, 0, sizeof r); r.n = 1; r.color[0] = &col;
    rp_pass_set_rt(&g_fake_cmd, &r);
    CHECK(rp_pass_begin(&g_fake_cmd));
    const nvn_gpu_pass_desc *pd = last_pass();
    CHECK(pd && pd->w == 360 && pd->h == 70 && view_host_w(pd->color[0].view) == 0 && g_nbl == 0);
    if (mode) CHECK(g_rs_cand_no == 1 && g_rs_cand_ok == 0 && rp_rs_live() == 0);
    rp_pass_end(&g_fake_cmd);
    nvn_be_sub_commit(); fake_complete(NVN_GPU_DONE_OK);
    nvn_be_tex_release(&col);
    pass_fresh();
}

int main(int argc, char **argv) {
    int mode = 0;
    if (argc > 1 && !strcmp(argv[1], "report")) { mode = 1; g_rs_rep_flag = 1; }
    else if (argc > 1 && !strcmp(argv[1], "50")) { mode = 50; g_rs_pct_flag = 50; }
    CHECK(rp_rs_on() == (mode == 50 ? RP_RS_SCALE : mode == 1 ? RP_RS_REPORT : RP_RS_OFF));
    t_rs_math();
    t_rs_flow(mode);
    t_rs_partner(mode);
    t_rs_small(mode);
    printf("t_nvn_rscale（%s）：%d 项检查，%d 项红\n", mode == 50 ? "50%" : mode == 1 ? "只报告" : "关", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
