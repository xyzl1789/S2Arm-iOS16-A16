// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdint.h>
#include <string.h>

// 本局的普通图形输入；只从已经校验的规范输入及实际管线配方还原，不落盘。
enum nvk_draw_topology { NVK_TOPO_UNKNOWN, NVK_TOPO_POINTS, NVK_TOPO_LINES, NVK_TOPO_TRIANGLES,
                         NVK_TOPO_LINES_ADJ, NVK_TOPO_TRIANGLES_ADJ };

struct nvk_warm_draw {
    uint8_t topology;
    uint8_t uint_slots, sint_slots, unknown_slots;
};

static inline void nvk_warm_output_type(struct nvk_warm_draw *d, unsigned i, const char *type) {
    if (type && !strcmp(type, "Uint")) d->uint_slots |= 1u << i;
    else if (type && !strcmp(type, "Sint")) d->sint_slots |= 1u << i;
    else if (!type || strcmp(type, "Float")) d->unknown_slots |= 1u << i;
}

static inline enum nvk_draw_topology nvk_warm_topology(uint32_t prim) {
    switch (prim) {
        case 0x0: return NVK_TOPO_POINTS;
        case 0x1: case 0x2: case 0x3: return NVK_TOPO_LINES;
        case 0xA: case 0xB: return NVK_TOPO_LINES_ADJ;
        case 0x4: case 0x5: case 0x6: case 0x7: case 0x8: case 0x9: case 0xE: return NVK_TOPO_TRIANGLES;
        case 0xC: case 0xD: return NVK_TOPO_TRIANGLES_ADJ;
        default: return NVK_TOPO_UNKNOWN;
    }
}

static inline const char *nvk_topology_name(unsigned topology) {
    static const char *const names[] = { NULL, "Points", "Lines", "Triangles", "LinesAdjacency", "TrianglesAdjacency" };
    return topology < sizeof names / sizeof names[0] ? names[topology] : NULL;
}

static inline enum nvk_draw_topology nvk_topology_from_name(const char *name) {
    for (unsigned i = NVK_TOPO_POINTS; name && i <= NVK_TOPO_TRIANGLES_ADJ; i++)
        if (!strcmp(name, nvk_topology_name(i))) return (enum nvk_draw_topology)i;
    return NVK_TOPO_UNKNOWN;
}
