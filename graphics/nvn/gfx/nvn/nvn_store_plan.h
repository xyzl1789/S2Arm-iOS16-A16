// 推迟定存储的判定规则（后端 android/native/nvn/backend_vulkan.c ds_decide 用；回放宿主单测 t_nvn_replay test_store_plan 按内容模型核，带负对照）。
// 一个物理通道收的时候，已经知道这一段写过哪些附件，再定每个附件的存储操作：
//   · 开通道时定的不是 STORE（诊断开关的 DONT_CARE）：照旧；
//   · 这一段没写过：设备有 STORE_OP_NONE 就 NONE（内容原样留在存储里、零写回，之后按 LOAD 续开或别人采样都读到原内容）；
//     没有就 STORE——不能换 DONT_CARE，之后会不会再读不知道；
//   · 写过：STORE。只有「已证明这个逻辑通道结束后、下一次整片覆盖之前没人读」且这一段之后不是同一通道按 LOAD 续开（切开）时才 DONT_CARE。
//     切开那一段之后紧跟的就是一次读（续开的 LOAD），所以永远轮不到 DONT_CARE。
// 只读深度：这一段深度模板都没写、没有管线开着深度写、没被直接采样、反馈快照开着（附件被采样时走快照，描述符里不是附件本身）。
#ifndef NVN_STORE_PLAN_H
#define NVN_STORE_PLAN_H
enum { NSP_STORE = 0, NSP_NONE = 1, NSP_DONTCARE = 2 };
static inline int nsp_store(int base, int written, int none_ok, int no_read_after, int continues) {
    if (base != NSP_STORE) return base;
    if (!written) return none_ok ? NSP_NONE : NSP_STORE;
    return no_read_after && !continues ? NSP_DONTCARE : NSP_STORE;
}
static inline int nsp_ro_depth(int ro_on, int ds_written, int depth_write_pipe, int sampled, int feedback_copy_on) {
    return ro_on && !ds_written && !depth_write_pipe && !sampled && feedback_copy_on;
}
// 薄通道 a（nvk_thin_empty）：一段物理通道开着时没录过会干活的调用（work = 0；只有绑定 / 动态状态 / 推送常量这类纯状态调用）、每个附件都按 LOAD 开且没被写（written = 0）
//   → 这一段 = 每个附件载入原内容、原样存回，内容零变化，可以整段不开（同步另换一道等价屏障）。有一样就照开：清除负载 / DONT_CARE 载入算写过；
//   遮挡查询、存储写（只能在绘制里）、续接并进来的后续绘制都会先录成会干活的调用。
static inline int nsp_skip_empty(int on, int written, int work) { return on && !written && !work; }
#endif
