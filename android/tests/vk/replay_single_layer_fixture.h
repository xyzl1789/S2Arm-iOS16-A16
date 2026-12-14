// SPDX-License-Identifier: Apache-2.0
// 单层夹具始终挂上它声明的全部颜色和深度附件。开通道和实际绘制由各自的 Vulkan 入口负责。
#pragma once
#include "rp_exec.h"
#include <assert.h>

const tex_t *rp_pass_slot_tex(int slot) {
    const p_set_rt *rt = rp_pass_target();
    return rt && slot >= 0 && slot < rt->n && slot < 8 ? rt->color[slot] : NULL;
}

int rp_pass_ds_attached(void) {
    const p_set_rt *rt = rp_pass_target();
    return rt && rt->depth;
}

uint32_t rp_pass_layer_count(void) {
    return rp_pass_ds_attached() || rp_pass_slot_tex(0) ? 1u : 0u;
}

void rp_pass_want_slice(nvn_gpu_cmd cmd, int slice) {
    (void)cmd;
    assert(slice == -1 || slice == 0);
}

// 这些用例的颜色槽集合固定，没有可额外挂入的目标，也没有诊断抓帧的续开路径。
uint8_t rp_pass_superset_extra(uint32_t mask, const void *rec) { (void)mask; (void)rec; return 0; }
void rp_pass_superset_allow(int allow) { (void)allow; }
int rp_pass_split_ok(void) { return 0; }

// 既不动态摘深度，也不启用全屏绘制的载入诊断。
void rp_pass_ds_next(nvn_gpu_cmd cmd, int uses_ds) { (void)cmd; (void)uses_ds; }
void rp_pass_fs_next(int candidate, uint32_t mask) { (void)candidate; (void)mask; }
