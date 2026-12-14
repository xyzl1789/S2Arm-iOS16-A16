// 回放核心的内部分辨率（对照 nvn_rscale.inc / nvn_rscale_ops.inc 的 Metal 实现；语义照 Ryujinx 分辨率缩放，MIT）：
//   可缩的渲染目标的后端存储按比例 s 建小，游戏看不见（贴图描述、游戏常量、游戏坐标都是原尺寸），换算只在碰后端的地方做：
//   通道尺寸、视口 / 裁剪 / 清除矩形（rp_pass.c、rp_draw.c fill_dyn）、片元坐标倍率（支持缓冲 render_scale[0]）。
// 两个开关（nvn_plat_flag，缺省都关；进程内第一次用到时读）：
//   nvk_res_scale        整数百分比，100 = 关（缺省）；25..99 = 按这个比例缩；> 100 的放大还没接，按 100。
//   nvk_res_scale_report 1 = 只出覆盖面报告（S0）：比例照旧 1，每份第一次当渲染目标的存储打一行可不可缩、原因，
//                        之后按缩放时的规矩判「会不会退回原尺寸」、原因各打一行；画面与比例 100 逐字节相同。
// 两个开关都关时每个入口第一句返回（rp_rs_on() == 0），行为与没有本文件时逐字节相同。
// 实现在 rp_rscale.inc（rp_res.c 末尾 include：换存储要动存储表与视图缓存）。只编回放核一部分的宿主单测不链 rp_res.c：
//   调用方对下面「要 rp_res.c」的入口写弱引用（弱链接[replay]），并且只在 rp_rs_on() 非 0 时调。线程：[提交]（rp_rs_on 本身任何线程都可以问）。
#pragma once
#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include "nvn_obj.h"
#include "nvn_backend.h"
#include "nvn_plat.h"

enum { RP_RS_OFF = 0, RP_RS_REPORT = 1, RP_RS_SCALE = 2 };
// 设定比例（百分比）：100 = 不缩。开关读法只有这一处，各文件各自缓存一份（同一进程里读到的是同一组开关）
static inline int rp_rs_pct_from_flags(void) {
    int pct = nvn_plat_flag("nvk_res_scale", 100);
    if (pct >= 100 || pct <= 0) return 100;
    return pct < 25 ? 25 : pct;
}
static inline int rp_rs_mode_from_flags(void) {
    if (rp_rs_pct_from_flags() < 100) return RP_RS_SCALE;
    return nvn_plat_flag("nvk_res_scale_report", 0) ? RP_RS_REPORT : RP_RS_OFF;
}
// 当前模式：0 关 / 1 只报告 / 2 缩放。提交线程之外也会问（nvk_shader.c 的 build / 库程序共用比对键在预热线程上跑），缓存用原子量：
//   几个线程同时第一次问，各自读开关算出同一个值再写，结果一样；普通 int 在 TSan 下是数据竞争。
static inline int rp_rs_on(void) {
    static _Atomic int m = -1;
    int v = atomic_load_explicit(&m, memory_order_relaxed);
    if (v < 0) { v = rp_rs_mode_from_flags(); atomic_store_explicit(&m, v, memory_order_relaxed); }
    return v;
}
// 画布长度 → 存储长度：⌈v·s⌉，至少 1（Ryujinx GetCreateInfo）；s == 1 原样
static inline uint32_t rp_rs_up(uint32_t v, float s) {
    if (s == 1.0f) return v;
    uint32_t r = (uint32_t)ceil((double)v * (double)s - 1e-6);
    return r ? r : 1;
}
// 画布矩形 → 存储矩形：起点向下取整、终点向上取整，盖住画布矩形碰到的每个存储像素（Ryujinx 裁剪缩放）。s == 1 不动
static inline void rp_rs_rect(float s, int32_t *x, int32_t *y, uint32_t *w, uint32_t *h) {
    if (s == 1.0f) return;
    double x0 = floor((double)*x * s), y0 = floor((double)*y * s);
    double x1 = ceil(((double)*x + (double)*w) * s - 1e-6), y1 = ceil(((double)*y + (double)*h) * s - 1e-6);
    *x = (int32_t)x0; *y = (int32_t)y0;
    *w = x1 > x0 ? (uint32_t)(x1 - x0) : 0; *h = y1 > y0 ? (uint32_t)(y1 - y0) : 0;
}

// ---------- 下面的入口要 rp_res.c（只在 rp_rs_on() 非 0 时调）----------
int rp_rs_live(void);   // 现在已缩（报告模式下：判成会缩）的存储份数；0 = 读法检查不必扫
// 开通道前（rp_pass.c pass_begin_colors，通道关着）：给这一组目标定比例，返回本遍比例（1 = 原尺寸）。
//   ts：这组目标的全部颜色图与深度图（不论这一笔挂不挂）；why：调用方已知的「这个槽不可缩」原因（影子附件），NULL = 照规则判。
//   同一遍的附件比例必须一致：有一个不可缩 / 已退回，全遍退回 1（已缩的换回原尺寸存储，内容按缩放拷贝带回）。只在缩放模式做事
float rp_rs_pass_pre(nvn_gpu_cmd c, const tex_t *const *ts, const char *const *why, int n);
// 开通道之后（通道已开、各附件存储都已建）：报告模式按同样的规则判一遍，只记状态、打报告，不换存储
void rp_rs_pass_post(const tex_t *const *ts, const char *const *why, int n);
// 这个贴图号的存储现在是不是已缩（报告模式：判成会缩）。2 = 已缩（退回要换存储，调用方先收通道）、1 = 报告模式里会缩、0 = 不是
int rp_rs_state_id(int id);
// 退回原尺寸（拉黑，Ryujinx BlacklistScale）：已缩的换回原尺寸存储并把内容按缩放拷贝带回；调用方保证 c 不在通道里。
//   mark_none：还没定比例的也记成不缩（存储图像：以后当渲染目标也不缩）。按贴图号 / 按贴图对象两种入口
void rp_rs_native_id(nvn_gpu_cmd c, int id, const char *why, int mark_none);
void rp_rs_native(nvn_gpu_cmd c, const tex_t *t, const char *why);
// 待退回队列（整池数组建表时发现缩放图，那时不能换存储）：下一个安全点（开通道前 / 派发前）清。返回 1 = 队列里有
int rp_rs_queued(void);
void rp_rs_flush(nvn_gpu_cmd c);
// 这张贴图的存储比例（没缩 = 1）：贴图清除（rp_clear_tex.c）按它换算矩形
float rp_rs_scale_of(const tex_t *t);
// 这个贴图号的存储比例（没缩 = 1）：片元着色器的取图倍率 render_scale[1..] 按它写（rp_draw.c，倍率表精确的项）
float rp_rs_scale_id(int id);
// 覆盖面读数：缩放的贴图被倍率表精确的片元着色器取纹素 / 查尺寸（si = render_scale 下标），每份存储打一行「内部分辨率 精确取纹素」
void rp_rs_exact_note(int id, int si);
