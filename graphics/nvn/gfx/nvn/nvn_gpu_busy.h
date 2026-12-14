// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// GPU 忙累计（hle_nvn.c 的 s2a_gpu_busy_ms 用；纯状态，单测 graphics/nvn/tests/t_gpu_busy.c）。
// 逐帧 GPU 时间（后端 nvn_be_gpu_ms，晚 8 帧入账）≥ 0 才算读数；拿到第一笔读数之前一直是 -1（没有读数），之后才是累计毫秒。
// 为什么不从 0 起（#48 P8，维护者 issuecomment-7236819314）：读数方（runtime/src/qladder.c 档位梯子、runtime/src/energy.c）
//   只把 -1 当「没有读数」。累计从 0 起时，一个一直拿不到读数的后端（安卓新回放层原先 nvn_be_gpu_ms 恒报 0）也报 0，
//   梯子就把它算成「GPU 忙 0%」：卡一下就压回原帧率，还记成 CPU 跟不上、整局不再升回。
#pragma once

typedef struct { double ms; int have; } nvn_gpu_busy;   // ms：已入账的逐帧 GPU 时间之和；have：入过账没有

// 一帧的 GPU 时间入账：frame_ms < 0 是这一帧没有读数，不入账
static inline void nvn_gpu_busy_add(nvn_gpu_busy *b, double frame_ms) { if (frame_ms >= 0) { b->ms += frame_ms; b->have = 1; } }
// 累计 GPU 忙毫秒；还没有任何读数时 -1
static inline double nvn_gpu_busy_ms(const nvn_gpu_busy *b) { return b->have ? b->ms : -1; }
