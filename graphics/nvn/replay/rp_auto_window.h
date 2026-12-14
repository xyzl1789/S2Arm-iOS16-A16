// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
#pragma once
#include <stdint.h>

// Replay-thread state (resource users hold the resource mutex). Count eligible
// operations, so an idle queue neither probes nor ages an unobserved workload.
struct rp_auto_window {
    uint64_t saved, offered;
    unsigned samples, cuts, poor, cooldown;
};

static inline int rp_auto_probe(struct rp_auto_window *w) {
    if (!w->cooldown) return 1;
    w->cooldown--;
    return 0;
}

// Eight observations per window. Require a quarter of eligible bytes/pixels
// saved and at most one additional pass per eight operations. Two poor windows
// withdraw; after 48 cheap bypasses one probe window can restore steady use.
static inline void rp_auto_observe(struct rp_auto_window *w, uint64_t saved,
                                   uint64_t offered, unsigned cuts) {
    w->saved += saved;
    w->offered += offered;
    w->cuts += cuts;
    if (++w->samples < 8) return;
    if (w->saved && w->saved >= w->offered / 4 + (w->offered % 4 != 0) && w->cuts <= 1) {
        w->poor = 0;
    } else if (++w->poor >= 2) {
        w->poor = 1;
        w->cooldown = 48;
    }
    w->samples = w->cuts = 0;
    w->saved = w->offered = 0;
}
