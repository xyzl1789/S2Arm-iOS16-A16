// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// xs_entry 切栈帧布局（字节偏移，相对帧底 = 切栈后的 sp = 槽里的 cur）：唯一定义处。
// entry.S 按它开帧、写帧；安卓 Vulkan / 原生窗口反向调用（android/native/direct_callback.c）按它找外层帧里的客体 sp 和槽。
// 两边各写一份数字曾经分叉（11-25 帧从 208 扩到 400 字节，读方仍按旧偏移，裁剪回调一进就判「帧主人不匹配」abort）。
#ifndef S2A_XS_FRAME_H
#define S2A_XS_FRAME_H
#define XS_FRAME_SIZE   400   // 整帧（开帧后再按 16 对齐向下取）
#define XS_FRAME_ARGS   256   // [0, 256) 客体栈参数副本（AAPCS64 32 格）
#define XS_FRAME_GSP    256   // 客体 sp（其后 +8 是旧 cur）
#define XS_FRAME_FP     272   // 帧记录 fp, lr
#define XS_FRAME_SLOT   288   // 本线程槽指针
#define XS_FRAME_RETQ   304   // 惰性取核钩子保存 q0..q3（[304, 368)）
#endif
