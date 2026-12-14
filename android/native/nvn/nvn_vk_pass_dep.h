// SPDX-License-Identifier: Apache-2.0
// 渲染通道外部依赖收窄的判定（纯函数，宿主单测 android/tests/nvk_pass_dep_test.c）。
//
// 现状（backend_vulkan.c pass_deps）：每个通道进来时等此前一切写、而且连顶点 / 分块阶段都等（dst = ALL_GRAPHICS），
// 出去时此后一切都等本通道的附件写（dst = ALL_COMMANDS）。分块 GPU 上下一个通道的顶点 / 分块因此不能和上一个通道的片元重叠，
// 每开一个通道排空一次（洞穴每帧 130 个通道）。
//
// 收窄后的约定：通道的外部依赖只挡片元阶段（所有通道一致，不破坏与建管线用的通道模板的兼容）；
// 本通道开头之前（通道外）再按下面的判定，只在「这个通道的顶点前各阶段要读的东西，此前有写还没对顶点阶段可见」时补一道到顶点阶段的屏障。
//
// 「顶点前各阶段」= 取间接参数、取顶点 / 索引、顶点 / 细分 / 几何着色器。片元阶段读写不在这里管（外部依赖照旧挡住）。
#ifndef NVN_VK_PASS_DEP_H
#define NVN_VK_PASS_DEP_H
#include <stdint.h>

// 此前的、还没对顶点阶段可见的写（按来源分）
enum {
    NVK_PD_W_XFER     = 1u << 0,   // 写缓冲的传输：缓冲拷贝 / 图像回读到缓冲 / 填充 / 更新，可能写进顶点 / 索引 / 间接参数 / 常量 / 纹理缓冲
    NVK_PD_W_COMPUTE  = 1u << 1,   // 计算派发的存储缓冲 / 存储图像写（含间接参数）
    NVK_PD_W_GSTORE   = 1u << 2,   // 图形着色器的存储缓冲 / 存储图像写、变换反馈
    NVK_PD_W_ATTACH   = 1u << 3,   // 渲染通道的附件写（只可能被当贴图采样读到）
    NVK_PD_W_XFER_IMG = 1u << 4,   // 只写图像的传输：缓冲到图像 / 图像拷贝 / blit / 清图 / 解析（图像各有独占内存、不和缓冲别名，只可能被当贴图读到）
};
// 只可能被当贴图 / 图像读到的写：顶点前阶段不采样图像、也不写，就不用为它们补屏障（开通道时可以先不补，留到通道里遇到 pd_prefrag 的笔）
#define NVK_PD_W_IMG_ONLY (NVK_PD_W_ATTACH | NVK_PD_W_XFER_IMG)

// 本通道顶点前各阶段的用法
enum {
    NVK_PD_U_VTX_INPUT = 1u << 0,   // 顶点 / 索引缓冲
    NVK_PD_U_INDIRECT  = 1u << 1,   // 间接绘制参数
    NVK_PD_U_VS_TEX    = 1u << 2,   // 顶点前着色器采样 / 读图像
    NVK_PD_U_VS_BUF    = 1u << 3,   // 顶点前着色器读常量 / 存储缓冲
    NVK_PD_U_VS_WRITE  = 1u << 4,   // 顶点前着色器写（存储写、变换反馈）：和此前任何读写都有先后，一律补
    NVK_PD_U_UNKNOWN   = 1u << 8,   // 这个通道里的绘制还没看全（通道开着时还会来新的笔）：按最坏算
};

// 开通道之前要不要补一道「此前写 → 顶点前各阶段读写」的屏障
static inline int nvk_pd_need_vertex_barrier(uint32_t pending_writes, uint32_t use) {
    if (!pending_writes) return 0;
    if (use & (NVK_PD_U_UNKNOWN | NVK_PD_U_VS_WRITE)) return 1;
    // 传输 / 计算 / 图形存储写：缓冲和图像都可能写到，顶点前任何读都算
    if (pending_writes & (NVK_PD_W_XFER | NVK_PD_W_COMPUTE | NVK_PD_W_GSTORE))
        if (use & (NVK_PD_U_VTX_INPUT | NVK_PD_U_INDIRECT | NVK_PD_U_VS_TEX | NVK_PD_U_VS_BUF)) return 1;
    // 附件写、只写图像的传输只会以贴图的形式被读到
    if ((pending_writes & NVK_PD_W_IMG_ONLY) && (use & NVK_PD_U_VS_TEX)) return 1;
    return 0;
}

// 段内跟踪：哪些写还没对顶点阶段可见
typedef struct { uint32_t pending; } nvk_pd_track;
static inline void nvk_pd_note_write(nvk_pd_track *t, uint32_t w) { t->pending |= w; }
// 一道能到顶点阶段的屏障之后（游戏屏障落成的 full_barrier、或本判定补的那道）：此前的写都可见了
static inline void nvk_pd_note_vertex_barrier(nvk_pd_track *t) { t->pending = 0; }
// 开通道：返回要不要先补屏障；补了就清零（调用方在通道外录这道屏障）
static inline int nvk_pd_pass_begin(nvk_pd_track *t, uint32_t use) {
    int need = nvk_pd_need_vertex_barrier(t->pending, use);
    if (need) t->pending = 0;
    return need;
}
// 收通道：本通道写过附件；顶点前或片元阶段有存储写的，再加图形存储写
static inline void nvk_pd_pass_end(nvk_pd_track *t, int storage_writes) {
    t->pending |= NVK_PD_W_ATTACH | (storage_writes ? NVK_PD_W_GSTORE : 0u);
}

// ---- 只读深度模板留在原通道（backend_vulkan_feedback.inc feedback_prepare）----
// 只读掩码（feedback_read_mask）：颜色 bit0..7、深度模板物理附件 bit8，置位的附件这一物理通道 LOAD + STORE_NONE、可被原地采样。
// 每笔按实际采样集合重建只读掩码；掩码一变就拆通道重开。典型乒乓：一笔采样深度（深度测试不写）→ 只读重开，
// 下一笔不采样深度也不写深度 → 按重建结果又拆回可写，再下一笔采样深度又拆回只读。
// 本笔既不采样也不写深度模板（两面都算，写判定见 feedback_writes）时，深度模板留在只读态对本笔同样合法：
// 只在「留下之后与当前通道的只读面完全一致」时留——这样本笔不拆通道（或能借上一份快照）；别的面反正要拆的，
// 按本笔真实集合重建（深度模板回到可写），不把只读态带进新开的通道。
// cur = 当前物理通道的只读掩码；want = 本笔重建出的只读掩码；writes = 本笔会写的附件（同一位编号）。返回本笔用的只读掩码。
#define NVK_FB_READ_DS ((uint16_t)(1u << 8))
static inline uint16_t nvk_fb_read_keep_ds(uint16_t cur, uint16_t want, uint16_t writes) {
    if (!(cur & NVK_FB_READ_DS) || (want & NVK_FB_READ_DS) || (writes & NVK_FB_READ_DS)) return want;
    return (uint16_t)(want | NVK_FB_READ_DS) == cur ? cur : want;
}
#endif
