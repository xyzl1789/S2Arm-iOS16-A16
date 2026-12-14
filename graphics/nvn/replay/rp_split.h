// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
#pragma once
// 并行回放切 chunk 规划器（纯逻辑）：把一次提交（submit）的命令流按「顶层通道关闭」边界切成若干 chunk，
// 供后续轮次把各 chunk 交给并行录制者（每 chunk 独立段命令缓冲 + 前缀状态快照）。
// 只认命令号与分类位，不碰回放状态与平台件，宿主单测直接链（graphics/nvn/tests/t_rp_split.c）。
//
// 分类三位语义（执行契约，改这里要同改 rp_exec.c 的前缀走与 skip_defer 录制模式）：
//   pass_close：该命令后当前通道保证已关（切点候选；只取顶层命令的关通道作切点）。
//   hazard：CPU 侧顺序语义无法推迟/分份 → 整条提交不拆（回读 OP_COPY_T2B、遮挡复位 OP_RESET_COUNTER）。
//   defer：CPU 侧效果由「前缀走」在主线程按流序完成（段栅栏发布、事件回写登记、同步校验、条件渲染判定、
//          计数器报告的条件渲染注记）；并行录制者以 skip_defer 模式跳过这些命令的 CPU 侧。
//          OP_REPORT_COUNTER 的录制侧（时间戳查询命令 + 回写表项）仍由录制者按流序做，故它同时是 defer + 录制侧。
// OP_CALL / OP_JUMP 不是 hazard：预扫递归扁平化数通道、沿跳转链走；切点只落顶层。
#include <stdint.h>

enum { RP_SPLIT_MAX_CHUNKS = 4, RP_SPLIT_MAX_BOUNDS = 4096, RP_SPLIT_MIN_PASSES = 8 };

typedef struct rp_split_bound {
    uint64_t ptr;        // 切点后第一条命令的地址（= 关通道命令地址 + 其大小）
    unsigned pass_cum;   // 含本关通道在内的累计通道数（顶层+嵌套）
} rp_split_bound;

typedef struct rp_split_plan {
    unsigned n;                            // chunk 数；1 = 串行（不拆）
    uint64_t start_ptr[RP_SPLIT_MAX_CHUNKS];   // 各 chunk 首命令地址；start_ptr[0] 由调用方保证 = 提交首命令
    unsigned passes[RP_SPLIT_MAX_CHUNKS];  // 各 chunk 内通道数
    unsigned total_passes;
    unsigned hazard_seen;
    unsigned capped;                       // 边界数超 RP_SPLIT_MAX_BOUNDS 或走步超限
} rp_split_plan;

// 分类：命令号 → 三位。表与回放语义同源，改 OP 语义要同改这里与单测。
void rp_split_classify(unsigned op, unsigned char *pass_close, unsigned char *hazard, unsigned char *defer);

// 规划：b[0..nb) 为顶层关通道边界（pass_cum 递增）；total_passes = 全提交通道数（应等于末边界的 pass_cum 或 +END 计法由调用方定）。
// 贪心均分：第 j 块目标累计 j*total/K，取第一个 pass_cum >= 目标且给后面每块留足 min_passes 的边界。
// 返回 chunk 数并填 *out（start_ptr[0] 不动，由调用方填）；不拆时 n=1、passes[0]=total_passes。
unsigned rp_split_plan_bounds(const rp_split_bound *b, unsigned nb, unsigned total_passes, unsigned min_passes, unsigned max_chunks, rp_split_plan *out);
