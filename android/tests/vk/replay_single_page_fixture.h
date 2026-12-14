// SPDX-License-Identifier: Apache-2.0
// 两个夹具的整个客体池只占一个对齐页。沿用各自模拟的跟踪状态和页代号。
#pragma once
#include "nvn_dirty.h"

int nvn_dirty_tracked(const void *addr, size_t len) {
    return len && rp_pool_find((uintptr_t)addr, len, NULL, NULL) && nvn_dirty_span(addr, len);
}

long nvn_dirty_written_pages(const void *span, const void *addr, size_t len, uint64_t stamp,
                             uint64_t *bits, size_t nbits) {
    if (!len) return 0;
    if (!nbits || !nvn_dirty_tracked(addr, len)) return -1;
    uint64_t generation;
    if (nvn_dirty_page_gens(span, addr, len, &generation, 1) != 1) return -1;
    bits[0] = generation > stamp;
    return 1;
}

int nvn_dirty_since(const void *addr, size_t len, uint64_t stamp) {
    if (!len) return 0;
    uint64_t bits = 0;   // 写页函数失败时不写它；先置 0，免 GCC -O1 报可能未初始化
    return nvn_dirty_written_pages(nvn_dirty_span(addr, len), addr, len, stamp, &bits, 1) < 0 || bits != 0;
}
