#include "control.h"
#include "../../../graphics/nvn/gfx/nvn/nvn_ctl.h"   // 控制段两种布局（NVN1 / Switch 2 的 NVN2）：计算阶段线程组与共享内存在哪

int s2a_control_parse_cs(const uint8_t *control, size_t bytes, struct s2a_cs_facts *out) {
    if (!control || !out) return S2A_CONTROL_ARGUMENT;
    // Switch 2：NVN2 控制段只有 0xd8 / 0xe0 字节（只凭字节认：魔数 / 版本对、长度在 NVN2 范围），线程组 +0x58、共享 +0x64；
    //   按 Switch 1 的 ≥ 0x758 一律报短 = 安卓 Switch 2 款计算着色器全被挡在请求之前
    int v2 = bytes <= UINT32_MAX && nvn_ctl_v2_bytes(control, (uint32_t)bytes);
    if (bytes < (v2 ? nvn_ctl_cs_need(1) : S2A_CONTROL_CS_MIN_BYTES)) return S2A_CONTROL_SHORT;
    uint32_t local[3], shared;
    nvn_ctl_cs(control, v2, local, &shared);
    uint32_t x = local[0], y = local[1], z = local[2];
    if (!x || !y || !z) return S2A_CONTROL_LOCAL_ZERO;
    if ((uint64_t)x * y * z > S2A_CONTROL_CS_MAX_INVOCATIONS) return S2A_CONTROL_LOCAL_LIMIT;
    if (shared > S2A_CONTROL_CS_MAX_SHARED) return S2A_CONTROL_SHARED_LIMIT;
    out->local[0] = x; out->local[1] = y; out->local[2] = z;
    out->shared_bytes = (shared + 15u) / 16u * 16u;
    return S2A_CONTROL_OK;
}
