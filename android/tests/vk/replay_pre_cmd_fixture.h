// SPDX-License-Identifier: Apache-2.0
// 链 rp_res.c / rp_entry.c、不链 rp_exec.c 的夹具：没有命令循环，也就没有打开的提交。
//   三个入口给 rp_exec.c 在提交之外的真返回值：没有热路径属主（rp_hot_own）、没有前置缓冲可录（rp_pre_cmd）、没有可交的前置段（rp_pre_flush）。
//   rp_res.c 按需落回（gland_sync）拿不到前置缓冲就照常记失败、退回原路径。
#pragma once
#include "rp_exec.h"

int rp_hot_own(void) { return 0; }
nvn_gpu_cmd rp_pre_cmd(void) { return NULL; }
uint64_t rp_pre_flush(void) { return 0; }
